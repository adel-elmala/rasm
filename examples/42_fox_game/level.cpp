#include "level.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
    void addBox(Level &level, float x0, float y0, float z0, float x1, float y1, float z1)
    {
        level.boxes.push_back({glm::vec3(std::min(x0, x1), y0, std::min(z0, z1)), glm::vec3(std::max(x0, x1), y1, std::max(z0, z1))});
    }

    // A wall from a to b, 0.9 m thick, in pieces about 2 m long whose tops have crumbled by up to ruin meters.
    void addWall(Level &level, glm::vec2 a, glm::vec2 b, float height, float ruin)
    {
        const float length = glm::distance(a, b);
        const int pieces = std::max(1, static_cast<int>(length / 2.0f + 0.5f));
        const glm::vec2 along = (b - a) / static_cast<float>(pieces);
        const glm::vec2 side = glm::abs(along.x) > glm::abs(along.y) ? glm::vec2(0.0f, 0.45f) : glm::vec2(0.45f, 0.0f);
        for (int i = 0; i < pieces; ++i)
        {
            const glm::vec2 from = a + along * static_cast<float>(i);
            const glm::vec2 to = from + along;
            // Any number that looks unplanned and is the same in every run.
            const float crumbled = 0.5f + 0.5f * std::sin(from.x * 12.9f + from.y * 7.3f);
            addBox(level, std::min(from.x, to.x) - side.x, 0.0f, std::min(from.y, to.y) - side.y, std::max(from.x, to.x) + side.x, height - ruin * crumbled, std::max(from.y, to.y) + side.y);
        }
    }

    void addLantern(Level &level, uint32_t index, float x, float floor, float z)
    {
        addBox(level, x - 0.3f, floor, z - 0.3f, x + 0.3f, floor + 0.6f, z + 0.3f);
        level.lanterns[index] = glm::vec3(x, floor + 0.6f, z);
    }
}

Level makeLevel()
{
    Level level;
    level.start = glm::vec3(0.0f, 0.0f, 20.0f);
    level.goal = glm::vec3(0.0f, 0.6f, -33.0f);

    // The walls around it, with the gate in the north.
    addWall(level, {-24.0f, 24.0f}, {24.0f, 24.0f}, 4.2f, 1.0f);
    addWall(level, {-24.0f, -24.0f}, {-24.0f, 24.0f}, 4.2f, 1.2f);
    addWall(level, {24.0f, -24.0f}, {24.0f, 24.0f}, 4.2f, 1.2f);
    addWall(level, {-24.0f, -24.0f}, {-3.0f, -24.0f}, 4.2f, 0.8f);
    addWall(level, {3.0f, -24.0f}, {24.0f, -24.0f}, 4.2f, 0.8f);
    for (float side : {-1.0f, 1.0f})
        addBox(level, side * 2.0f, 0.0f, -24.8f, side * 3.4f, 5.4f, -23.2f);
    addBox(level, -3.6f, GATE_HEIGHT, -24.7f, 3.6f, 4.6f, -23.3f);
    level.gate = static_cast<uint32_t>(level.boxes.size());
    addBox(level, -2.0f, 0.0f, -24.2f, 2.0f, GATE_HEIGHT, -23.8f);

    // The first court, and its way out.
    addWall(level, {-23.0f, 10.0f}, {-2.5f, 10.0f}, 3.2f, 1.6f);
    addWall(level, {2.5f, 10.0f}, {23.0f, 10.0f}, 3.2f, 1.6f);
    addLantern(level, 0, 5.0f, 0.0f, 13.5f);
    addBox(level, -9.0f, 0.0f, 14.0f, -7.8f, 2.6f, 15.2f);
    addBox(level, -12.5f, 0.0f, 17.5f, -11.3f, 1.3f, 18.7f);
    addBox(level, 11.0f, 0.0f, 17.0f, 12.2f, 3.1f, 18.2f);

    // The hall in the west: a whole roof, one door and two slits in the south wall, so it is dark inside.
    addBox(level, -22.0f, 0.0f, -8.0f, -9.5f, 0.15f, 6.0f);
    addBox(level, -22.0f, 0.0f, -8.5f, -9.0f, 3.6f, -7.6f);
    addBox(level, -22.5f, 0.0f, -8.5f, -21.6f, 3.6f, 6.5f);
    addBox(level, -9.9f, 0.0f, -7.6f, -9.0f, 3.6f, -2.5f);
    addBox(level, -9.9f, 0.0f, 0.5f, -9.0f, 3.6f, 6.5f);
    addBox(level, -9.9f, 2.7f, -2.5f, -9.0f, 3.6f, 0.5f);
    const float slits[] = {-21.6f, -18.0f, -17.3f, -14.0f, -13.3f, -9.9f};
    for (int i = 0; i < 6; i += 2)
        addBox(level, slits[i], 0.0f, 5.6f, slits[i + 1], 3.6f, 6.5f);
    for (int i = 1; i < 5; i += 2)
    {
        addBox(level, slits[i], 0.0f, 5.6f, slits[i + 1], 1.2f, 6.5f);
        addBox(level, slits[i], 2.9f, 5.6f, slits[i + 1], 3.6f, 6.5f);
    }
    addBox(level, -22.8f, 3.6f, -8.8f, -8.7f, 4.0f, 6.8f);
    for (float x : {-18.0f, -13.5f})
    {
        for (float z : {-4.5f, 2.5f})
            addBox(level, x - 0.35f, 0.15f, z - 0.35f, x + 0.35f, 3.6f, z + 0.35f);
    }
    addLantern(level, 1, -19.3f, 0.15f, -1.0f);

    // In the east, broken pillars to jump across, each higher than the last, up to what is left of a floor.
    addBox(level, 10.0f, 0.0f, 3.2f, 11.6f, 0.7f, 4.8f);
    addBox(level, 13.0f, 0.0f, 3.0f, 14.6f, 1.4f, 4.6f);
    addBox(level, 16.0f, 0.0f, 2.4f, 17.6f, 2.1f, 4.0f);
    addBox(level, 18.8f, 0.0f, -0.6f, 20.4f, 2.6f, 1.0f);
    addBox(level, 16.5f, 2.6f, -7.5f, 22.0f, 3.1f, -2.6f);
    for (float x : {16.9f, 21.6f})
    {
        for (float z : {-7.1f, -3.0f})
            addBox(level, x - 0.4f, 0.0f, z - 0.4f, x + 0.4f, 2.6f, z + 0.4f);
    }
    addLantern(level, 2, 19.3f, 3.1f, -6.0f);

    // In the north west, a lantern behind turns.
    addWall(level, {-20.0f, -12.0f}, {-7.0f, -12.0f}, 2.8f, 0.9f);
    addWall(level, {-7.0f, -12.0f}, {-7.0f, -18.0f}, 2.8f, 0.9f);
    addWall(level, {-16.0f, -16.0f}, {-10.5f, -16.0f}, 2.8f, 0.9f);
    addWall(level, {-16.0f, -16.0f}, {-16.0f, -20.0f}, 2.8f, 0.9f);
    addLantern(level, 3, -13.3f, 0.0f, -18.0f);

    // In the north east, a tower with stairs along two of its sides.
    addBox(level, 10.0f, 0.0f, -20.0f, 16.0f, 3.6f, -14.0f);
    for (int i = 0; i < 6; ++i)
        addBox(level, 16.0f, 0.0f, -14.5f - static_cast<float>(i) * 0.9f, 18.0f, 0.3f * static_cast<float>(i + 1), -15.4f - static_cast<float>(i) * 0.9f);
    addBox(level, 16.0f, 0.0f, -22.0f, 18.0f, 1.8f, -19.9f);
    for (int i = 0; i < 6; ++i)
        addBox(level, 16.0f - static_cast<float>(i) * 0.9f, 0.0f, -22.0f, 15.1f - static_cast<float>(i) * 0.9f, 1.8f + 0.3f * static_cast<float>(i + 1), -20.0f);
    addBox(level, 10.0f, 3.6f, -14.5f, 16.0f, 4.2f, -14.0f);
    addBox(level, 15.5f, 3.6f, -20.0f, 16.0f, 4.2f, -14.5f);
    addLantern(level, 4, 13.5f, 3.6f, -16.5f);

    // Columns along the way from the first court to the gate. Some have fallen.
    for (int i = 0; i < 5; ++i)
    {
        const float z = 6.0f - 6.0f * static_cast<float>(i);
        const float heights[] = {3.6f, 1.1f, 3.6f, 2.7f, 3.6f, 3.6f, 3.6f, 0.8f, 3.6f, 3.6f};
        addBox(level, -4.9f, 0.0f, z - 0.4f, -4.1f, heights[i], z + 0.4f);
        addBox(level, 4.1f, 0.0f, z - 0.4f, 4.9f, heights[i + 5], z + 0.4f);
    }

    // The shades: in the hall, on the way to the gate, around the tower and in front of the turns in the north west.
    level.posts[0] = {{glm::vec3(-20.4f, 0.15f, -6.4f), glm::vec3(-11.0f, 0.15f, -6.4f)}};
    level.posts[1] = {{glm::vec3(0.0f, 0.0f, -8.0f), glm::vec3(0.0f, 0.0f, -16.0f)}};
    level.posts[2] = {{glm::vec3(20.8f, 0.0f, -21.5f), glm::vec3(20.8f, 0.0f, -9.5f)}};
    level.posts[3] = {{glm::vec3(-18.0f, 0.0f, -14.0f), glm::vec3(-8.6f, 0.0f, -14.0f)}};

    // Behind the gate: three round steps would be nicer, but boxes are what this level has.
    addBox(level, -4.0f, 0.0f, -37.0f, 4.0f, 0.3f, -29.0f);
    addBox(level, -2.8f, 0.0f, -35.8f, 2.8f, 0.6f, -30.2f);
    addWall(level, {-10.0f, -25.0f}, {-10.0f, -41.0f}, 2.0f, 1.2f);
    addWall(level, {10.0f, -25.0f}, {10.0f, -41.0f}, 2.0f, 1.2f);
    addWall(level, {-10.0f, -41.0f}, {10.0f, -41.0f}, 0.9f, 0.3f);
    return level;
}

glm::vec2 getOffset(const Box &box, const glm::vec3 &position)
{
    const glm::vec2 p(position.x, position.z);
    return p - glm::clamp(p, glm::vec2(box.min.x, box.min.z), glm::vec2(box.max.x, box.max.z));
}

float getFloor(const Level &level, const glm::vec3 &position, float radius)
{
    float floor = 0.0f;
    for (const Box &box : level.boxes)
    {
        if (box.max.y <= position.y + STEP_HEIGHT && glm::length(getOffset(box, position)) < 0.6f * radius)
            floor = std::max(floor, box.max.y);
    }
    return floor;
}

void applyPush(glm::vec3 &position, glm::vec3 &velocity, const glm::vec2 &push)
{
    const float length = glm::length(push);
    if (length == 0.0f)
        return;
    const glm::vec2 away = push / length;
    const float speed = std::min(velocity.x * away.x + velocity.z * away.y, 0.0f);
    position += glm::vec3(push.x, 0.0f, push.y);
    velocity -= glm::vec3(away.x, 0.0f, away.y) * speed;
}

void pushOutOfWalls(const Level &level, glm::vec3 &position, glm::vec3 &velocity, float radius, float height)
{
    // Twice: the way out of one wall can lead into the next.
    for (int pass = 0; pass < 2; ++pass)
    {
        for (const Box &box : level.boxes)
        {
            if (box.max.y <= position.y + STEP_HEIGHT || box.min.y >= position.y + height)
                continue;
            const glm::vec2 offset = getOffset(box, position);
            const float distance = glm::length(offset);
            if (distance >= radius || distance <= 0.0f)
                continue;
            applyPush(position, velocity, offset * ((radius - distance) / distance));
        }
    }
}

float castRay(const std::vector<Box> &boxes, const glm::vec3 &from, const glm::vec3 &to, float margin)
{
    const glm::vec3 way = to - from;
    float nearest = 1.0f;
    for (const Box &box : boxes)
    {
        // The ray is in the box where it is between all three pairs of planes.
        float enter = 0.0f;
        float leave = nearest;
        for (int axis = 0; axis < 3; ++axis)
        {
            const float low = box.min[axis] - margin - from[axis];
            const float high = box.max[axis] + margin - from[axis];
            if (std::abs(way[axis]) < 1e-6f)
            {
                if (low > 0.0f || high < 0.0f)
                    leave = -1.0f;
                continue;
            }
            const float a = low / way[axis];
            const float b = high / way[axis];
            enter = std::max(enter, std::min(a, b));
            leave = std::min(leave, std::max(a, b));
        }
        if (enter < leave)
            nearest = enter;
    }
    return nearest;
}
