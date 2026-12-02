#include "rasm/renderer.h"
#include "renderer/animation.h"
#include "renderer/gpuScene.h"
#include "renderer/uberMaterialTypes.h"

#include "spdlog/spdlog.h"

#include "glm/gtc/quaternion.hpp"

#include <algorithm>
#include <cmath>

namespace rasm
{
    namespace
    {
        // The attachment table's first size, in attached sub-meshes; it grows x2.
        constexpr uint32_t FIRST_ATTACHMENT_CAPACITY = 64;
    }

    namespace
    {
        bool hasInstanceRows(const GpuScene &scene, EntityHandle entity)
        {
            return entity.index < scene.entities.size() && scene.entities[entity.index].instanceCount > 0;
        }
    }

    // Where a detached entity stays, and what a scene file saves for one whose parent it leaves out.
    Transform toTransform(const glm::dmat4 &matrix)
    {
        glm::dvec3 scale(glm::length(glm::dvec3(matrix[0])), glm::length(glm::dvec3(matrix[1])), glm::length(glm::dvec3(matrix[2])));
        if (glm::determinant(glm::dmat3(matrix)) < 0.0)
            scale.x = -scale.x;
        glm::dmat3 rotation(1.0);
        for (int i = 0; i < 3; ++i)
        {
            if (scale[i] != 0.0)
                rotation[i] = glm::dvec3(matrix[i]) / scale[i];
        }
        return {.position = glm::dvec3(matrix[3]), .rotation = glm::quat(glm::normalize(glm::quat_cast(rotation))), .scale = glm::vec3(scale)};
    }

    // A child that waits for its mesh or its parent's is placed from the first sync where both have instance rows
    // (startAttachments).
    bool Renderer::attachEntity(EntityHandle child, EntityHandle parent, int32_t node)
    {
        if (!isLive(child) || !isLive(parent) || child == parent || node < 0)
        {
            spdlog::error("attachEntity: invalid child or parent handle, the same entity twice, or node {} (findAnimationNode gives -1 for a name it lacks).", node);
            return false;
        }
        GpuAnimation &animation = *gpuAnimation;
        const size_t entityCount = std::max(child.index, parent.index) + 1;
        if (animation.attachments.size() < entityCount)
            animation.attachments.resize(entityCount);
        if (animation.childCounts.size() < entityCount)
            animation.childCounts.resize(entityCount, 0);
        if (animation.childCounts[child.index] > 0 || animation.attachments[parent.index].parent.isValid())
        {
            spdlog::error("attachEntity: entity {} has entities attached to it, or entity {} is attached itself: attachments do not chain.", child.index, parent.index);
            return false;
        }
        if (child.index < animation.entityStates.size())
        {
            const EntityAnimation &state = animation.entityStates[child.index];
            if (state.playing || state.pending || state.rest || state.rootNode >= 0)
            {
                spdlog::error("attachEntity: entity {} plays an animation or is posed by its skeleton; an attached entity has no animation of its own.", child.index);
                return false;
            }
        }
        const MeshHandle parentMesh = registry.entities[parent.index].mesh;
        const MeshHandle childMesh = registry.entities[child.index].mesh;
        if (!isLive(parentMesh) || registry.meshes[parentMesh.index].state == MeshState::FAILED)
        {
            spdlog::error("attachEntity: entity {} has no mesh to attach to.", parent.index);
            return false;
        }
        if (registry.meshes[parentMesh.index].state == MeshState::READY &&
            (parentMesh.index >= animation.meshes.size() || static_cast<uint32_t>(node) >= animation.meshes[parentMesh.index].nodeCount))
        {
            spdlog::error("attachEntity: entity {} gets node {}, and its mesh has {} animation nodes.", parent.index, node,
                          parentMesh.index < animation.meshes.size() ? animation.meshes[parentMesh.index].nodeCount : 0);
            return false;
        }
        if (isLive(childMesh) && registry.meshes[childMesh.index].state == MeshState::READY && childMesh.index < animation.meshes.size() &&
            animation.meshes[childMesh.index].skinnedVertexCount > 0)
        {
            spdlog::error("attachEntity: entity {}'s mesh is skinned or morphed, which an attached entity cannot be.", child.index);
            return false;
        }

        // Moved to another node: its transform is now local to the new one.
        EntityAttachment &attachment = animation.attachments[child.index];
        if (attachment.parent.isValid())
        {
            deactivateAttachment(child);
            dropAttachment(child);
        }
        animation.attachments[child.index] = {.parent = parent, .node = static_cast<uint32_t>(node)};
        ++animation.childCounts[parent.index];
        animation.attachedEntities.push_back(static_cast<uint32_t>(child.index));
        // A child that waits for its parent is not drawn: its transform is not a world transform yet.
        if (!activateAttachment(child, gpuScene->syncCount + 1) && hasInstanceRows(*gpuScene, child))
            markDrawListsDirty(child);
        return animation.attachments[child.index].parent.isValid();
    }

    // The child keeps the place it has now (the CPU sampler at the clock now), as its world transform.
    void Renderer::detachEntity(EntityHandle child)
    {
        if (!isLive(child))
        {
            spdlog::error("detachEntity: invalid entity handle.");
            return;
        }
        GpuAnimation &animation = *gpuAnimation;
        if (child.index >= animation.attachments.size() || !animation.attachments[child.index].parent.isValid())
            return;
        const EntityAttachment attachment = animation.attachments[child.index];
        if (attachment.active)
        {
            glm::dmat4 node(1.0);
            if (isLive(attachment.parent) && sampleNodeTransform(attachment.parent, attachment.node, node))
            {
                const Transform world = toTransform(node * registry.entities[child.index].transform.toMatrix());
                registry.entities[child.index].transform = world;
                // No motion from where the Animate pass drew it.
                if (child.index < gpuScene->entities.size())
                    gpuScene->entities[child.index].syncedTransform = world;
            }
            deactivateAttachment(child);
        }
        else if (hasInstanceRows(*gpuScene, child))
            markDrawListsDirty(child);
        dropAttachment(child);
    }

    // The child leaves its parent's list. The last child gone, a parent that plays nothing and has no skeleton is no
    // longer posed.
    void Renderer::dropAttachment(EntityHandle child)
    {
        GpuAnimation &animation = *gpuAnimation;
        const EntityHandle parent = animation.attachments[child.index].parent;
        animation.attachments[child.index] = {};
        std::erase(animation.attachedEntities, static_cast<uint32_t>(child.index));
        if (--animation.childCounts[parent.index] == 0 && isLive(parent) && parent.index < animation.entityStates.size())
        {
            EntityAnimation &state = animation.entityStates[parent.index];
            if (state.rest && !needsRestPose(parent))
            {
                state.rest = false;
                writeInstanceRows(parent, false);
            }
        }
    }

    bool Renderer::getAttachment(EntityHandle child, EntityHandle &parent, int32_t &node) const
    {
        const GpuAnimation &animation = *gpuAnimation;
        if (!isLive(child) || child.index >= animation.attachments.size() || !animation.attachments[child.index].parent.isValid())
            return false;
        parent = animation.attachments[child.index].parent;
        node = static_cast<int32_t>(animation.attachments[child.index].node);
        return true;
    }

    // A skinned mesh, and an entity with animation nodes that has attached entities, is posed at rest when it plays
    // nothing. A mesh with no nodes has nothing to pose: its children wait, and are detached once its rows come.
    bool Renderer::needsRestPose(EntityHandle entity) const
    {
        const GpuAnimation &animation = *gpuAnimation;
        const MeshHandle mesh = registry.entities[entity.index].mesh;
        if (mesh.index >= animation.meshes.size() || animation.meshes[mesh.index].nodeCount == 0)
            return false;
        if (animation.meshes[mesh.index].skinnedVertexCount > 0)
            return true;
        return entity.index < animation.childCounts.size() && animation.childCounts[entity.index] > 0;
    }

    // An attached child that waits for its parent is left out of the draw lists.
    bool Renderer::isAttachmentWaiting(EntityHandle entity) const
    {
        const GpuAnimation &animation = *gpuAnimation;
        return entity.index < animation.attachments.size() && animation.attachments[entity.index].parent.isValid() && !animation.attachments[entity.index].active;
    }

    // From syncGpuScene, once the entity has its instance rows: its own attachment, and those of its children.
    void Renderer::startAttachments(EntityHandle entity, uint32_t firstSync)
    {
        GpuAnimation &animation = *gpuAnimation;
        if (entity.index < animation.attachments.size() && animation.attachments[entity.index].parent.isValid())
            activateAttachment(entity, firstSync);
        if (entity.index >= animation.childCounts.size() || animation.childCounts[entity.index] == 0)
            return;
        const std::vector<uint32_t> children = animation.attachedEntities;
        for (const uint32_t child : children)
        {
            if (animation.attachments[child].parent == entity)
                activateAttachment(registry.entities[child].handle, firstSync);
        }
    }

    // Takes the child's transforms and attachment rows once both entities have instance rows, and poses a parent that
    // plays nothing at rest. A node or mesh that turns out wrong once loaded detaches the child with an error.
    bool Renderer::activateAttachment(EntityHandle child, uint32_t firstSync)
    {
        GpuAnimation &animation = *gpuAnimation;
        const EntityAttachment pending = animation.attachments[child.index];
        if (pending.active)
            return true;
        const EntityHandle parent = pending.parent;
        if (!hasInstanceRows(*gpuScene, child) || !hasInstanceRows(*gpuScene, parent))
            return false;
        const MeshHandle parentMesh = registry.entities[parent.index].mesh;
        const MeshHandle childMesh = registry.entities[child.index].mesh;
        if (parentMesh.index >= animation.meshes.size() || pending.node >= animation.meshes[parentMesh.index].nodeCount)
        {
            spdlog::error("attachEntity: entity {} gets node {}, and its mesh has {} animation nodes; entity {} is detached.", parent.index, pending.node,
                          parentMesh.index < animation.meshes.size() ? animation.meshes[parentMesh.index].nodeCount : 0, child.index);
            detachEntity(child);
            return false;
        }
        if (childMesh.index < animation.meshes.size() && animation.meshes[childMesh.index].skinnedVertexCount > 0)
        {
            spdlog::error("attachEntity: entity {}'s mesh is skinned or morphed, which an attached entity cannot be; it is detached.", child.index);
            detachEntity(child);
            return false;
        }

        if (animation.entityStates.size() <= parent.index)
            animation.entityStates.resize(parent.index + 1);
        if (!animation.entityStates[parent.index].playing && !animation.entityStates[parent.index].rest)
        {
            if (!takeAnimationRow(parent, firstSync))
            {
                detachEntity(child);
                return false;
            }
            EntityAnimation &state = animation.entityStates[parent.index];
            state.rest = true;
            state.resetSync = firstSync;
            writeInstanceRows(parent, false);
        }

        const uint32_t count = gpuScene->entities[child.index].instanceCount;
        uint64_t firstTransform = 0;
        if (!animation.transformRanges.allocate(count, firstTransform) &&
            (!growAnimationBuffers(animation.transformCapacity + count, animation.poseCapacity, animation.jointCapacity, animation.skinnedCapacity, firstSync) ||
             !animation.transformRanges.allocate(count, firstTransform)))
        {
            spdlog::error("attachEntity: entity {} cannot be placed: the animation buffers cannot grow; it is detached.", child.index);
            detachEntity(child);
            return false;
        }
        uint64_t firstRow = 0;
        bool room = true;
        if (animation.attachmentTable.capacity() == 0)
        {
            room = animation.attachmentTable.create(ctx, "Animation Attachment Table", sizeof(gfx::AnimationAttachmentData), FIRST_ATTACHMENT_CAPACITY);
            animation.attachmentRanges.reset(FIRST_ATTACHMENT_CAPACITY);
        }
        while (room && !animation.attachmentRanges.allocate(count, firstRow))
        {
            const uint32_t capacity = std::max(animation.attachmentTable.capacity() * 2, animation.attachmentTable.capacity() + count);
            room = animation.attachmentTable.grow(ctx, capacity);
            if (room)
                animation.attachmentRanges.grow(capacity);
        }
        if (!room)
        {
            animation.transformRanges.free(firstTransform, count);
            spdlog::error("attachEntity: the attachment table cannot grow past {} rows; entity {} is detached.", animation.attachmentTable.capacity(), child.index);
            detachEntity(child);
            return false;
        }
        EntityAttachment &attachment = animation.attachments[child.index];
        attachment.active = true;
        attachment.firstTransform = static_cast<uint32_t>(firstTransform);
        attachment.firstRow = static_cast<uint32_t>(firstRow);
        attachment.count = count;
        attachment.resetSync = firstSync;
        writeInstanceRows(child, false);
        markDrawListsDirty(child);
        return true;
    }

    // Its rows are written free and its ranges reused at once: the passes write a range anew each frame for the entity
    // that holds it, whose first frame has no motion from the frame before.
    void Renderer::deactivateAttachment(EntityHandle child)
    {
        GpuAnimation &animation = *gpuAnimation;
        EntityAttachment &attachment = animation.attachments[child.index];
        if (!attachment.active)
            return;
        const gfx::AnimationAttachmentData freed{.parentRow = UINT32_MAX};
        for (uint32_t i = 0; i < attachment.count; ++i)
            animation.attachmentTable.setRow(attachment.firstRow + i, &freed);
        animation.attachmentRanges.free(attachment.firstRow, attachment.count);
        animation.transformRanges.free(attachment.firstTransform, attachment.count);
        attachment.active = false;
        writeInstanceRows(child, false);
    }

    // The child's transform, local to the node, times each sub-mesh's: small offsets, which floats keep.
    void Renderer::writeAttachmentRows(EntityHandle child)
    {
        GpuAnimation &animation = *gpuAnimation;
        if (child.index >= animation.attachments.size() || !animation.attachments[child.index].active)
            return;
        const EntityAttachment &attachment = animation.attachments[child.index];
        const Entity &entity = registry.entities[child.index];
        const Mesh &mesh = registry.meshes[entity.mesh.index];
        const glm::dmat4 local = entity.transform.toMatrix();
        for (uint32_t i = 0; i < attachment.count; ++i)
        {
            const glm::mat4 rows = glm::transpose(glm::mat4(local * glm::dmat4(mesh.subMeshes[i].transform)));
            gfx::AnimationAttachmentData row{.local = {rows[0], rows[1], rows[2]},
                                             .parentRow = animation.entityStates[attachment.parent.index].row,
                                             .node = attachment.node,
                                             .transformRow = attachment.firstTransform + i,
                                             .resetSync = attachment.resetSync};
            animation.attachmentTable.setRow(attachment.firstRow + i, &row);
        }
    }

    // A clip that can turn the node inside out, or a mirrored parent (when the child is placed or moved), draws the child
    // without face culling.
    bool Renderer::attachmentCanMirror(EntityHandle child) const
    {
        const GpuAnimation &animation = *gpuAnimation;
        if (child.index >= animation.attachments.size() || !animation.attachments[child.index].active)
            return false;
        const EntityAttachment &attachment = animation.attachments[child.index];
        const MeshAnimation &parentMesh = animation.meshes[registry.entities[attachment.parent.index].mesh.index];
        const Transform &parentTransform = registry.entities[attachment.parent.index].transform;
        if (attachment.node >= parentMesh.keys.nodes.size())
            return false;
        // A clip that can flip the node, a node mirrored at rest (a negative scale in its chain), a mirrored parent.
        const bool restMirrored = glm::determinant(glm::mat3(getNodeWorld(parentMesh.keys, {}, attachment.node, 0.0))) < 0.0f;
        return parentMesh.nodeMirrors[attachment.node] != 0 || restMirrored || parentTransform.scale.x * parentTransform.scale.y * parentTransform.scale.z < 0.0f;
    }

    // Before the entity or its mesh goes: it leaves its parent, and its children leave it, where they are now.
    void Renderer::releaseEntityAttachments(EntityHandle entity)
    {
        GpuAnimation &animation = *gpuAnimation;
        if (entity.index < animation.attachments.size() && animation.attachments[entity.index].parent.isValid())
            detachEntity(entity);
        if (entity.index >= animation.childCounts.size() || animation.childCounts[entity.index] == 0)
            return;
        const std::vector<uint32_t> children = animation.attachedEntities;
        for (const uint32_t child : children)
        {
            if (animation.attachments[child].parent == entity)
                detachEntity(registry.entities[child].handle);
        }
    }
}
