"""Drive the RASM C API from Python with ctypes, as a language binding does: no C compiler, only the shared library.

It makes a headless renderer, a red quad in front of a camera and a sun, and renders a few frames: one view with
rasm_render, then the last frame two views with rasm_render_views (each with the sun's shadow), the whole image and a small one in the top-right
corner. The quad and the cameras stand 6370 km from the origin, in Earth-centred coordinates, placed in
doubles, which give the positions back bit for bit. It copies the last two frames back and checks their pixels: red
in the middle of every view, the background at the top-left corner. Then it builds a frame of its own with the render graph: the scene passes and the tone map into a
target, and a pass whose callback is a Python function (ctypes CFUNCTYPE) that draws the target into the window with red
and blue swapped, so the quad comes out blue. The callback reads the target's texture and its bindless slot in the
callback, checks that a history target's copies swap each frame, and that a call that would start a frame is refused
while the graph records; a rasm_commands kept past its callback is refused too, and a graph whose renderer was
destroyed fails cleanly. With --slangc, the pass's pipeline is made from SPIR-V that slangc compiles from the same
source, which checks the SPIR-V path of rasm_create_pipeline; with --backend another than vulkan, SPIR-V must be
refused. The debug calls (the debug view, frozen culling,
the meshlet path, the inspection) are set and read back. The structs below mirror include/rasm/rasm_c.h field by field.

The UI: the renderer runs with the UI on and a UI callback that is a Python function. It checks Dear ImGui's
version and the layout check (the sizes a binding mirrors, then a wrong version and a wrong index size, which fail with
the reason), that a call that would start a frame or change the callback is refused inside it, and that it runs every
frame. With --cimgui, a cimgui shared library (built with RASM_C_IMGUI_EXAMPLE) is a second copy of Dear ImGui: Python
gives it RASM's allocator and context, draws a window with it from the callback, and the window's title bar is checked
in the last frame.

Scene files: with an AssetLoader on a temporary asset root, a save of the scene fails while its quad, made in
code, has no file; rasm_save_mesh_file writes it as a .rmesh, the save names it, rasm_scene_load makes the scene again
(the quad's position is the saved double, bit for bit, and it draws red), and a second save gives the same bytes. A
file whose path leaves the asset root is refused.

    python tests/c_api/ctypes_smoke.py <path to rasm_c.dll / librasm_c.dylib / librasm_c.so>
        [--shader-dir DIR] [--frames N] [--out frame.png] [--validation] [--slangc PATH] [--cimgui PATH] [--backend NAME]

Without --shader-dir the library looks for its shaders beside itself, where `cmake --install` puts them.
Exit code 0 when the picture is right.
"""

import argparse
import ctypes
import os
import subprocess
import sys
import tempfile
from ctypes import CFUNCTYPE, POINTER, Structure, byref, c_bool, c_char_p, c_double, c_float, c_int32, c_uint32, c_uint64, c_uint8, c_void_p

API_VERSION = 2 << 16
OK = 0
TRUE = 1
LOG_LEVEL_ERROR = 4
SHADER_LIBRARY = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "shaders", "lib")
BACKENDS = ("vulkan", "dx12", "metal", "webgpu", "default")  # by RASM_BACKEND_*

ERROR_INVALID_ARGUMENT = -1
ERROR_FAILED = -2
# The frames scene_file draws of the loaded scene.
SCENE_FILE_FRAMES = 3
BROKEN_GRAPH_FRAMES = 2     # a graph that cannot compile still runs its frames, without passes
INVALID_INDEX = 0xFFFFFFFF
FORMAT_R8G8B8A8_SRGB = 2
FORMAT_R16G16B16A16_SFLOAT = 6
FORMAT_D32_SFLOAT = 10
FORMAT_BC7_UNORM = 17
PASS_TYPE_GRAPHICS = 0
PASS_ACCESS_READ_RENDER_TARGET = 2
PASS_ACCESS_READ_PREVIOUS_RENDER_TARGET = 3
PASS_ACCESS_WRITE_RENDER_TARGET = 8
PASS_ACCESS_WRITE_SWAPCHAIN = 9

# rasm_log_callback: RASM_CALL is the C default (cdecl), which CFUNCTYPE is.
LogCallback = CFUNCTYPE(None, c_void_p, c_uint32, c_char_p)
# rasm_pass_callback: the user data and the pass's rasm_commands, valid only during the call.
PassCallback = CFUNCTYPE(None, c_void_p, c_void_p)
# rasm_ui_callback: the user data.
UiCallback = CFUNCTYPE(None, c_void_p)

# What a binding mirrors of Dear ImGui 1.92.6, built as RASM's (IMGUI_DISABLE_OBSOLETE_FUNCTIONS, 16-bit indices), on a
# 64-bit platform: sizeof ImGuiIO, ImGuiStyle, ImVec2, ImVec4, ImDrawVert, ImDrawIdx, as cimgui.h has them.
IMGUI_VERSION = b"1.92.6"
IMGUI_SIZES = (3000, 1296, 8, 16, 20, 2)
# ImGui's dark style's TitleBgActive, as the sRGB numbers the UI draws.
TITLE_BAR = (41, 74, 122)


class Handle(Structure):
    _fields_ = [("id", c_uint64)]


class Vec2(Structure):
    _fields_ = [("x", c_float), ("y", c_float)]


class Vec3(Structure):
    _fields_ = [("x", c_float), ("y", c_float), ("z", c_float)]


class Vec4(Structure):
    _fields_ = [("x", c_float), ("y", c_float), ("z", c_float), ("w", c_float)]


class DMat4(Structure):
    _fields_ = [("m", c_double * 16)]


class DVec3(Structure):
    _fields_ = [("x", c_double), ("y", c_double), ("z", c_double)]


class ClipPlane(Structure):
    _fields_ = [("point", DVec3), ("normal", Vec3)]


class SectionFill(Structure):
    _fields_ = [("size", c_uint32), ("enabled", c_uint32), ("hatch_color", Vec4), ("hatch_spacing", c_float), ("hatch_width", c_float)]


class TileDesc(Structure):
    _fields_ = [("size", c_uint32), ("parent", Handle), ("center", DVec3), ("radius", c_double), ("geometric_error", c_double),
                ("refine", c_uint32), ("estimated_bytes", c_uint64)]


class TileContent(Structure):
    _fields_ = [("size", c_uint32), ("entities", c_void_p), ("entity_count", c_uint32), ("meshes", c_void_p), ("mesh_count", c_uint32),
                ("materials", c_void_p), ("material_count", c_uint32), ("textures", c_void_p), ("texture_count", c_uint32)]


class TileCut(Structure):
    _fields_ = [("scene", Handle), ("tiles", POINTER(Handle)), ("tile_count", c_uint32)]


class Transform(Structure):
    _fields_ = [("position", DVec3), ("rotation", Vec4), ("scale", Vec3)]


class NativeWindow(Structure):
    _fields_ = [("type", c_uint32), ("display", c_void_p), ("window", c_void_p),
                ("pixel_width", c_uint32), ("pixel_height", c_uint32), ("content_scale", c_float)]


class RendererConfig(Structure):
    _fields_ = [("size", c_uint32), ("app_name", c_char_p), ("window_width", c_int32), ("window_height", c_int32),
                ("native_window", NativeWindow), ("enable_validation", c_uint32), ("enable_sync_validation", c_uint32),
                ("enable_gpu_validation", c_uint32), ("preferred_backend", c_uint32), ("shader_dir", c_char_p),
                ("cache_dir", c_char_p)] + \
               [(name, c_uint32) for name in (
                   "geometry_pool_vertices", "geometry_pool_colors", "geometry_pool_skins", "geometry_pool_morphs",
                   "geometry_pool_indices", "geometry_pool_sub_meshes", "geometry_pool_meshlets",
                   "geometry_pool_meshlet_data", "max_instances", "max_lights", "max_materials",
                   "max_animated_entities", "animation_pool_bytes", "max_morph_weights", "show_stats")] + \
               [("fixed_delta_time", c_float), ("occlusion_culling", c_uint32), ("mesh_lods", c_uint32),
                ("lod_error_pixels", c_float), ("forced_lod", c_int32), ("meshlet_path", c_uint32),
                ("max_view_meshlets", c_uint32), ("async_compute", c_uint32), ("transfer_queue", c_uint32),
                ("clustered_lighting", c_uint32), ("host_image_copy", c_uint32), ("bloom", c_uint32),
                ("ui", c_uint32), ("anti_aliasing", c_uint32), ("max_bindless_textures", c_uint32),
                ("geometry_pool_points", c_uint32), ("compute_points", c_uint32), ("shader_threads", c_uint32),
                ("shader_pack", c_char_p), ("shader_pack_only", c_uint32), ("shader_record", c_char_p),
                ("max_particles", c_uint32), ("present_mode", c_uint32),
                ("occlusion_min_draws", c_uint32), ("padding0", c_uint32), ("ambient_occlusion", c_uint32),
                ("padding1", c_uint32), ("environment_shadows", c_uint32)]


class Vertex(Structure):
    _fields_ = [("position", Vec3), ("normal", Vec3), ("uv", Vec2 * 3), ("tangent", Vec4)]


class TextureTransform(Structure):
    _fields_ = [("offset", Vec2), ("rotation", c_float), ("scale", Vec2)]


class TerrainMaterial(Structure):
    _fields_ = [("heights", Handle), ("height_scale", c_float), ("height_offset", c_float), ("min_height", c_float),
                ("max_height", c_float), ("skirt", c_float), ("sphere_radius", c_double)]


class VectorMaterial(Structure):
    _fields_ = [("color", Vec4), ("width", c_float), ("width_unit", c_uint32), ("facing", c_uint32), ("dash_length", c_float),
                ("gap_length", c_float), ("outline_color", Vec4), ("outline_width", c_float), ("draw_order", c_int32),
                ("depth", c_uint32)]


class ScalarRange(Structure):
    _fields_ = [("min", c_float), ("max", c_float), ("log", c_uint32), ("clamp", c_uint32)]


class PointMaterial(Structure):
    _fields_ = [("color", Vec4), ("size", c_float), ("size_unit", c_uint32), ("shape", c_uint32), ("color_mode", c_uint32),
                ("colormap", Handle), ("range", ScalarRange), ("density", c_float), ("size_mode", c_uint32), ("max_size", c_float)]


class ScalarColors(Structure):
    _fields_ = [("color_mode", c_uint32), ("colormap", Handle), ("range", ScalarRange)]


class MaterialDesc(Structure):
    _fields_ = [("size", c_uint32), ("type", c_uint32), ("textures", Handle * 6), ("tex_coords", c_uint32 * 6),
                ("texture_transforms", TextureTransform * 6), ("params", c_float * 12), ("double_sided", c_uint32),
                ("alpha_mode", c_uint32), ("alpha_cutoff", c_float), ("terrain", TerrainMaterial), ("vector", VectorMaterial),
                ("font", Handle), ("points", PointMaterial), ("glyphs", ScalarColors), ("vector_colors", ScalarColors),
                ("blend_method", c_uint32), ("point_scalar", c_uint32), ("clipped", c_uint32)]


class LightDesc(Structure):
    _fields_ = [("size", c_uint32), ("type", c_uint32), ("intensity", c_float), ("range", c_float), ("color", Vec3),
                ("position", DVec3), ("direction", Vec3), ("inner_cone_angle", c_float),
                ("outer_cone_angle", c_float)]


class CameraProjection(Structure):
    _fields_ = [("size", c_uint32), ("type", c_uint32)] + [(name, c_float) for name in (
        "fov_y", "aspect", "near_z", "far_z", "left", "right", "bottom", "top")]


class ViewRect(Structure):
    _fields_ = [("x", c_float), ("y", c_float), ("width", c_float), ("height", c_float)]


class ShadowDesc(Structure):
    _fields_ = [("size", c_uint32), ("light", Handle), ("cascade_count", c_uint32), ("map_size", c_uint32),
                ("distance", c_float), ("split_lambda", c_float), ("light_size", c_float)]


class View(Structure):
    _fields_ = [("size", c_uint32), ("scene", Handle), ("camera", Handle), ("rect", ViewRect), ("target", Handle),
                ("window", Handle), ("bloom", c_uint32), ("anti_aliasing", c_uint32), ("shadow_count", c_uint32),
                ("shadows", POINTER(ShadowDesc)), ("ambient_occlusion", c_uint32), ("padding0", c_uint32),
                ("environment_shadows", c_uint32)]


class AutoExposure(Structure):
    _fields_ = [("size", c_uint32), ("enabled", c_uint32), ("minimum", c_float), ("maximum", c_float), ("brighten_seconds", c_float), ("darken_seconds", c_float)]


class Sky(Structure):
    _fields_ = [("size", c_uint32), ("sun_direction", Vec3), ("sun_intensity", c_float), ("altitude", c_float), ("haze", c_float), ("ground_color", Vec3), ("sun_disk", c_uint32)]


class SceneFog(Structure):
    _fields_ = [("size", c_uint32), ("enabled", c_uint32), ("visibility", c_float), ("scale_height", c_float), ("base_height", ctypes.c_double), ("color", Vec3),
                ("from_sky", c_uint32), ("sky_amount", c_float)]


class AmbientOcclusion(Structure):
    _fields_ = [("size", c_uint32), ("radius", c_float), ("strength", c_float)]


class EnvironmentShadows(Structure):
    _fields_ = [("size", c_uint32), ("distance", c_float), ("strength", c_float)]


class Inspection(Structure):
    _fields_ = [("size", c_uint32), ("target", c_char_p), ("kind", c_uint32), ("attachment", c_uint32), ("face", c_uint32),
                ("level", c_uint32), ("sample", c_uint32), ("channel", c_uint32), ("exposure", c_float),
                ("depth_range", c_float), ("entity", Handle)]


class RenderTargetDesc(Structure):
    _fields_ = [("size", c_uint32), ("name", c_char_p), ("width", c_uint32), ("height", c_uint32), ("color_formats", c_uint32 * 4),
                ("clear_color", Vec4), ("readable", c_uint32), ("swapchain_scale", c_float), ("depth_format", c_uint32),
                ("samples", c_uint32), ("history", c_uint32), ("storage", c_uint32),
                ("cube", c_uint32)]


class BufferDesc(Structure):
    _fields_ = [("size", c_uint32), ("name", c_char_p), ("usage", c_uint32), ("byte_size", c_uint64), ("host_visible", c_uint32),
                ("host_readable", c_uint32), ("staged", c_uint32), ("gpu_atomics", c_uint32)]


class ViewOutput(Structure):
    _fields_ = [("size", c_uint32), ("rect", ViewRect), ("target", Handle), ("window", Handle)]


class InputEvent(Structure):
    _fields_ = [("size", c_uint32), ("type", c_uint32), ("window", Handle), ("key", c_uint32), ("physical_key", c_uint32), ("down", c_uint32),
                ("repeat", c_uint32), ("modifiers", c_uint32), ("button", c_uint32), ("x", c_float), ("y", c_float), ("codepoint", c_uint32),
                ("dx", c_float), ("dy", c_float), ("path", c_char_p)]


class PassResource(Structure):
    _fields_ = [("access", c_uint32), ("face", c_uint32), ("id", c_uint64)]


class PassDesc(Structure):
    _fields_ = [("size", c_uint32), ("name", c_char_p), ("type", c_uint32), ("resources", POINTER(PassResource)),
                ("resource_count", c_uint32), ("execute", PassCallback), ("user_data", c_void_p)]


class ShaderStage(Structure):
    _fields_ = [("entry_point", c_char_p), ("spirv", c_void_p), ("spirv_size", c_uint64)]


class PipelineDesc(Structure):
    _fields_ = [("size", c_uint32), ("name", c_char_p), ("type", c_uint32), ("source", c_char_p), ("vertex", ShaderStage),
                ("fragment", ShaderStage), ("compute", ShaderStage), ("target", Handle), ("window", Handle),
                ("blend_mode", c_uint32), ("depth_test", c_uint32), ("depth_write", c_uint32), ("topology", c_uint32)]


# Draws the texture in the push constants over the whole output, red and blue swapped.
# gpuPtr.slang declares the textures, so the same source runs on every backend.
SWAP_SHADER = b"""
#include "gpuPtr.slang"
struct Push { uint4 source; };   // the slot in x
[[vk::push_constant]] ConstantBuffer<Push> pc;
struct VSOutput { float4 position : SV_POSITION; float2 uv : TEXCOORD0; };
[shader("vertex")] VSOutput vertMain(uint vertexID : SV_VertexID)
{
    VSOutput output;
    output.uv = float2((vertexID << 1) & 2, vertexID & 2);
    output.position = float4(output.uv.x * 2.0 - 1.0, 1.0 - output.uv.y * 2.0, 0.0, 1.0);
    return output;
}
[shader("fragment")] float4 fragMain(VSOutput input) : SV_TARGET
{
    return float4(getTexture(pc.source.x).Sample(input.uv).bgr, 1.0);
}
"""


class AssetLoaderConfig(Structure):
    _fields_ = [("size", c_uint32), ("asset_root", c_char_p), ("load_threads", c_uint32), ("load_memory_budget", c_uint64),
                ("cooked_root", c_char_p), ("cooked_only", c_uint32)]


class SceneMeshFile(Structure):
    _fields_ = [("mesh", Handle), ("path", c_char_p)]


class SceneSaveOptions(Structure):
    _fields_ = [("size", c_uint32), ("mesh_files", POINTER(SceneMeshFile)), ("mesh_file_count", c_uint32), ("skip_unsaved", c_uint32)]


class AnimationPlay(Structure):
    _fields_ = [("size", c_uint32), ("clip", c_uint32), ("start_time", c_double), ("clip_time", c_float), ("speed", c_float), ("loop", c_uint32),
                ("layer", c_uint32), ("fade_time", c_float), ("weight", c_float), ("cross_fade", c_uint32)]


class AnimationLayer(Structure):
    _fields_ = [("size", c_uint32), ("weight", c_float), ("fade_time", c_float), ("blend", c_uint32), ("mask_node", c_int32)]


class AnimationState(Structure):
    _fields_ = [("size", c_uint32), ("playing", c_uint32), ("clip", c_uint32), ("clip_time", c_float), ("speed", c_float), ("weight", c_float),
                ("loop", c_uint32), ("track_count", c_uint32)]


class AnimationEvent(Structure):
    _fields_ = [("time", c_float), ("id", c_uint32)]


class ParticleBurst(Structure):
    _fields_ = [("time", c_float), ("count", c_uint32), ("cycles", c_uint32), ("interval", c_float)]


class ParticleColorKey(Structure):
    _fields_ = [("time", c_float), ("color", Vec4)]


class ParticleSizeKey(Structure):
    _fields_ = [("time", c_float), ("size", c_float)]


class DecalDesc(Structure):
    _fields_ = [("size", c_uint32), ("position", DVec3), ("rotation", Vec4), ("half_extents", Vec3), ("albedo", Handle), ("normal", Handle),
                ("orm", Handle), ("tint", Vec4), ("opacity", c_float), ("normal_strength", c_float), ("orm_strength", c_float),
                ("angle_fade_start", c_float), ("angle_fade_end", c_float), ("fade_start", c_float), ("fade_end", c_float), ("priority", c_int32)]


class ParticleEmitterDesc(Structure):
    _fields_ = [("size", c_uint32), ("transform", Transform), ("parent", Handle), ("node", c_int32), ("capacity", c_uint32), ("seed", c_uint32),
                ("rate", c_float), ("bursts", ParticleBurst * 8), ("burst_count", c_uint32), ("shape", c_uint32), ("shape_size", Vec3),
                ("cone_angle", c_float), ("mesh_positions", POINTER(Vec3)), ("mesh_vertex_count", c_uint32), ("mesh_indices", POINTER(c_uint32)),
                ("mesh_index_count", c_uint32), ("speed", Vec2), ("lifetime", Vec2), ("particle_size", Vec2), ("spin", Vec2),
                ("random_rotation", c_uint32), ("inherit_velocity", c_float), ("gravity", Vec3), ("drag", c_float), ("noise_strength", c_float),
                ("noise_scale", c_float), ("noise_speed", c_float), ("collision", c_uint32), ("bounce", c_float), ("blend", c_uint32),
                ("texture", Handle), ("flipbook_columns", c_uint32), ("flipbook_rows", c_uint32), ("flipbook_frames", c_uint32),
                ("flipbook_fps", c_float), ("colors", ParticleColorKey * 8), ("color_count", c_uint32), ("sizes", ParticleSizeKey * 8),
                ("size_count", c_uint32), ("intensity", c_float), ("softness", c_float), ("stretch", c_float)]


class ImageData(Structure):
    _fields_ = [("width", c_uint32), ("height", c_uint32), ("format", c_uint32), ("pixels", POINTER(c_uint8)),
                ("byte_size", c_uint64)]


def declare(lib):
    signatures = {
        "rasm_get_version": (c_uint32, []),
        "rasm_get_transform": (c_int32, [c_void_p, Handle, POINTER(Transform)]),
        "rasm_update_transform": (c_int32, [c_void_p, Handle, POINTER(Transform)]),
        "rasm_get_camera_transform": (c_int32, [c_void_p, Handle, POINTER(Transform)]),
        "rasm_set_camera_transform": (c_int32, [c_void_p, Handle, POINTER(Transform)]),
        "rasm_update_light": (c_int32, [c_void_p, Handle, POINTER(LightDesc)]),
        "rasm_get_last_error": (c_char_p, []),
        "rasm_input_event_init": (c_int32, [POINTER(InputEvent), c_uint32]),
        "rasm_add_input_event": (c_int32, [c_void_p, POINTER(InputEvent)]),
        "rasm_poll_events": (None, [c_void_p]),
        "rasm_get_input_event_count": (c_uint32, [c_void_p]),
        "rasm_get_input_event": (c_int32, [c_void_p, c_uint32, POINTER(InputEvent)]),
        "rasm_set_log_callback": (None, [LogCallback, c_void_p]),
        "rasm_renderer_config_init": (c_int32, [POINTER(RendererConfig), c_uint32]),
        "rasm_light_desc_init": (c_int32, [POINTER(LightDesc), c_uint32]),
        "rasm_camera_projection_init": (c_int32, [POINTER(CameraProjection), c_uint32]),
        "rasm_renderer_create": (c_int32, [c_uint32, POINTER(RendererConfig), POINTER(c_void_p)]),
        "rasm_renderer_destroy": (None, [c_void_p]),
        "rasm_running": (c_uint32, [c_void_p]),
        "rasm_get_backend": (c_uint32, [c_void_p]),
        "rasm_render": (None, [c_void_p, Handle, Handle]),
        "rasm_view_init": (c_int32, [POINTER(View), c_uint32]),
        "rasm_tile_desc_init": (c_int32, [POINTER(TileDesc), c_uint32]),
        "rasm_tile_streamer_create": (c_int32, [c_void_p, Handle, c_void_p, POINTER(c_void_p)]),
        "rasm_tile_streamer_destroy": (None, [c_void_p]),
        "rasm_tile_streamer_create_tile": (Handle, [c_void_p, POINTER(TileDesc)]),
        "rasm_tile_streamer_set_views": (c_int32, [c_void_p, POINTER(View), c_uint32]),
        "rasm_tile_streamer_get_tiles_to_load": (POINTER(Handle), [c_void_p, POINTER(c_uint32)]),
        "rasm_tile_content_init": (c_int32, [POINTER(TileContent), c_uint32]),
        "rasm_tile_streamer_set_tile_content": (c_int32, [c_void_p, Handle, POINTER(TileContent)]),
        "rasm_tile_streamer_add_scene": (c_int32, [c_void_p, Handle]),
        "rasm_tile_streamer_get_scene_screen_error": (c_double, [c_void_p, Handle, DVec3, c_double, c_double]),
        "rasm_tile_streamer_get_scene_tile_screen_error": (c_double, [c_void_p, Handle, Handle]),
        "rasm_tile_streamer_update_cuts": (c_int32, [c_void_p, POINTER(TileCut), c_uint32]),
        "rasm_tile_streamer_is_tile_drawn_in": (c_uint32, [c_void_p, Handle, Handle]),
        "rasm_render_views": (c_int32, [c_void_p, POINTER(View), c_uint32]),
        "rasm_shadow_desc_init": (c_int32, [POINTER(ShadowDesc), c_uint32]),
        "rasm_set_debug_view": (c_int32, [c_void_p, c_uint32]),
        "rasm_get_debug_view": (c_uint32, [c_void_p]),
        "rasm_set_culling_frozen": (c_int32, [c_void_p, c_uint32]),
        "rasm_set_meshlet_path": (c_int32, [c_void_p, c_uint32]),
        "rasm_get_meshlet_path": (c_uint32, [c_void_p]),
        "rasm_inspection_init": (c_int32, [POINTER(Inspection), c_uint32]),
        "rasm_set_inspection": (c_int32, [c_void_p, POINTER(Inspection)]),
        "rasm_get_inspection": (c_uint32, [c_void_p, POINTER(Inspection), ctypes.c_char_p, c_uint32]),
        "rasm_set_ui_callback": (c_int32, [c_void_p, UiCallback, c_void_p]),
        "rasm_get_imgui_context": (c_void_p, [c_void_p]),
        "rasm_get_imgui_allocator_functions": (c_int32, [POINTER(c_void_p), POINTER(c_void_p), POINTER(c_void_p)]),
        "rasm_get_imgui_version": (c_char_p, [POINTER(c_uint32)]),
        "rasm_check_imgui_layout": (c_int32, [c_char_p] + [c_uint64] * 6),
        "rasm_create_scene": (Handle, [c_void_p]),
        "rasm_destroy_scene": (c_int32, [c_void_p, Handle]),
        "rasm_create_mesh": (Handle, [c_void_p, POINTER(Vertex), c_uint32, POINTER(c_uint32), c_uint32, POINTER(c_uint32)]),
        "rasm_create_material": (Handle, [c_void_p, c_uint32, POINTER(Handle), c_uint32, c_uint32]),
        "rasm_get_material": (c_int32, [c_void_p, Handle, POINTER(MaterialDesc)]),
        "rasm_update_material": (c_int32, [c_void_p, Handle, POINTER(MaterialDesc)]),
        "rasm_buffer_desc_init": (c_int32, [POINTER(BufferDesc), c_uint32]),
        "rasm_create_buffer": (Handle, [c_void_p, POINTER(BufferDesc)]),
        "rasm_destroy_buffer": (c_int32, [c_void_p, Handle]),
        "rasm_create_entity": (Handle, [c_void_p, c_char_p, Handle, Handle, POINTER(Transform)]),
        "rasm_add_entity_to_scene": (c_int32, [c_void_p, Handle, Handle]),
        "rasm_create_light": (Handle, [c_void_p, POINTER(LightDesc)]),
        "rasm_add_light_to_scene": (c_int32, [c_void_p, Handle, Handle]),
        "rasm_create_camera": (Handle, [c_void_p, POINTER(CameraProjection), POINTER(Transform)]),
        "rasm_add_camera_to_scene": (c_int32, [c_void_p, Handle, Handle]),
        "rasm_read_frame": (Handle, [c_void_p, c_uint32]),
        "rasm_take_readback": (c_int32, [c_void_p, Handle, c_void_p]),
        "rasm_image_create": (c_void_p, []),
        "rasm_image_destroy": (None, [c_void_p]),
        "rasm_image_get": (ImageData, [c_void_p]),
        "rasm_image_write_png": (c_int32, [c_void_p, c_char_p]),
        "rasm_get_light": (c_int32, [c_void_p, Handle, POINTER(LightDesc)]),
        "rasm_to_render_position": (Vec3, [DVec3, DVec3]),
        "rasm_get_glyph_orientation": (Vec4, [Vec3]),
        "rasm_render_target_desc_init": (c_int32, [POINTER(RenderTargetDesc), c_uint32]),
        "rasm_view_output_init": (c_int32, [POINTER(ViewOutput), c_uint32]),
        "rasm_pass_desc_init": (c_int32, [POINTER(PassDesc), c_uint32]),
        "rasm_pipeline_desc_init": (c_int32, [POINTER(PipelineDesc), c_uint32]),
        "rasm_render_graph_create": (c_int32, [c_void_p, POINTER(c_void_p)]),
        "rasm_render_graph_destroy": (None, [c_void_p]),
        "rasm_render_graph_create_render_target": (Handle, [c_void_p, POINTER(RenderTargetDesc)]),
        "rasm_render_graph_add_scene_passes": (c_int32, [c_void_p, Handle, Handle, Handle, c_void_p, c_uint32, c_void_p, c_uint32]),
        "rasm_render_graph_add_tone_map_pass": (c_int32, [c_void_p, Handle, Handle, Handle, POINTER(ViewOutput)]),
        "rasm_render_graph_add_pass": (c_int32, [c_void_p, POINTER(PassDesc)]),
        "rasm_render_graph_compile": (c_int32, [c_void_p]),
        "rasm_render_graph_execute": (c_int32, [c_void_p, Handle]),
        "rasm_create_pipeline": (Handle, [c_void_p, POINTER(PipelineDesc)]),
        "rasm_get_render_target_color": (Handle, [c_void_p, Handle, c_uint32]),
        "rasm_get_previous_render_target_color": (Handle, [c_void_p, Handle, c_uint32]),
        "rasm_get_bindless_texture_index": (c_uint32, [c_void_p, Handle]),
        "rasm_cmd_bind_pipeline": (c_int32, [c_void_p, Handle]),
        "rasm_cmd_push_constants": (c_int32, [c_void_p, c_void_p, c_uint32, c_uint32]),
        "rasm_cmd_draw": (c_int32, [c_void_p, c_uint32, c_uint32]),
        "rasm_cmd_end_gpu_timer": (c_int32, [c_void_p, c_uint32]),
        "rasm_cmd_set_scissor": (c_int32, [c_void_p, c_int32, c_int32, c_uint32, c_uint32]),
        "rasm_asset_loader_config_init": (c_int32, [POINTER(AssetLoaderConfig), c_uint32]),
        "rasm_asset_loader_create": (c_int32, [c_void_p, POINTER(AssetLoaderConfig), POINTER(c_void_p)]),
        "rasm_asset_loader_destroy": (None, [c_void_p]),
        "rasm_asset_loader_wait_for_loads": (None, [c_void_p]),
        "rasm_build_mesh": (c_int32, [c_void_p, c_uint32, c_void_p, c_uint32, c_void_p, c_void_p, POINTER(c_void_p)]),
        "rasm_mesh_build_destroy": (None, [c_void_p]),
        "rasm_save_mesh_file": (c_int32, [c_char_p, c_void_p]),
        "rasm_scene_save_options_init": (c_int32, [POINTER(SceneSaveOptions), c_uint32]),
        "rasm_scene_save": (c_int32, [c_void_p, c_void_p, Handle, c_char_p, POINTER(SceneSaveOptions)]),
        "rasm_scene_load": (c_int32, [c_void_p, c_void_p, c_char_p, POINTER(c_void_p)]),
        "rasm_loaded_scene_get_scene": (Handle, [c_void_p]),
        "rasm_loaded_scene_get_entities": (c_uint32, [c_void_p, POINTER(Handle), c_uint32]),
        "rasm_auto_exposure_init": (c_int32, [POINTER(AutoExposure), c_uint32]),
        "rasm_set_camera_auto_exposure": (c_int32, [c_void_p, Handle, POINTER(AutoExposure)]),
        "rasm_get_camera_auto_exposure": (c_int32, [c_void_p, Handle, POINTER(AutoExposure)]),
        "rasm_get_camera_shown_exposure": (c_float, [c_void_p, Handle]),
        "rasm_get_camera_exposure": (c_float, [c_void_p, Handle]),
        "rasm_sky_init": (c_int32, [POINTER(Sky), c_uint32]),
        "rasm_create_sky": (c_int32, [c_void_p, POINTER(Sky), POINTER(Handle)]),
        "rasm_update_sky": (c_int32, [c_void_p, Handle, POINTER(Sky)]),
        "rasm_get_sky": (c_int32, [c_void_p, Handle, POINTER(Sky)]),
        "rasm_get_sun_color": (c_int32, [POINTER(Sky), POINTER(Vec3)]),
        "rasm_scene_fog_init": (c_int32, [POINTER(SceneFog), c_uint32]),
        "rasm_set_scene_fog": (c_int32, [c_void_p, Handle, POINTER(SceneFog)]),
        "rasm_destroy_environment": (c_int32, [c_void_p, Handle]),
        "rasm_ambient_occlusion_init": (c_int32, [POINTER(AmbientOcclusion), c_uint32]),
        "rasm_set_camera_ambient_occlusion": (c_int32, [c_void_p, Handle, POINTER(AmbientOcclusion)]),
        "rasm_get_camera_ambient_occlusion": (c_int32, [c_void_p, Handle, POINTER(AmbientOcclusion)]),
        "rasm_render_graph_add_occluded_scene_passes": (c_int32, [c_void_p, Handle, Handle, Handle, c_void_p, c_uint32, c_void_p, c_uint32]),
        "rasm_environment_shadows_init": (c_int32, [POINTER(EnvironmentShadows), c_uint32]),
        "rasm_set_camera_environment_shadows": (c_int32, [c_void_p, Handle, POINTER(EnvironmentShadows)]),
        "rasm_get_camera_environment_shadows": (c_int32, [c_void_p, Handle, POINTER(EnvironmentShadows)]),
        "rasm_render_graph_add_scene_passes_with_effects": (c_int32, [c_void_p, Handle, Handle, Handle, c_void_p, c_uint32, c_void_p, c_uint32, c_uint32]),
        "rasm_set_camera_clip_planes": (c_int32, [c_void_p, Handle, POINTER(ClipPlane), c_uint32]),
        "rasm_section_fill_init": (c_int32, [POINTER(SectionFill), c_uint32]),
        "rasm_set_camera_section_fill": (c_int32, [c_void_p, Handle, POINTER(SectionFill)]),
        "rasm_get_camera_section_fill": (c_int32, [c_void_p, Handle, POINTER(SectionFill)]),
        "rasm_get_camera_clip_planes": (c_uint32, [c_void_p, Handle, POINTER(ClipPlane), c_uint32]),
        "rasm_make_clip_box": (c_int32, [DVec3, DVec3, Vec4, POINTER(ClipPlane)]),
        "rasm_loaded_scene_get_cameras": (c_uint32, [c_void_p, POINTER(Handle), c_uint32]),
        "rasm_loaded_scene_get_lights": (c_uint32, [c_void_p, POINTER(Handle), c_uint32]),
        "rasm_loaded_scene_find_entity": (Handle, [c_void_p, c_char_p]),
        "rasm_destroy_loaded_scene": (c_int32, [c_void_p, c_void_p]),
        "rasm_loaded_scene_destroy": (None, [c_void_p]),
        "rasm_get_animation_time": (c_double, [c_void_p]),
        "rasm_animation_play_init": (c_int32, [POINTER(AnimationPlay), c_uint32]),
        "rasm_play_animation": (c_int32, [c_void_p, Handle, POINTER(AnimationPlay)]),
        "rasm_animation_layer_init": (c_int32, [POINTER(AnimationLayer), c_uint32]),
        "rasm_set_animation_layer": (c_int32, [c_void_p, Handle, c_uint32, POINTER(AnimationLayer)]),
        "rasm_get_animation_state": (c_int32, [c_void_p, Handle, c_uint32, POINTER(AnimationState)]),
        "rasm_set_animation_events": (c_int32, [c_void_p, Handle, c_uint32, POINTER(AnimationEvent), c_uint32]),
        "rasm_get_animation_event_count": (c_uint32, [c_void_p]),
        "rasm_get_animation_node_count": (c_uint32, [c_void_p, Handle]),
        "rasm_find_animation_node": (c_int32, [c_void_p, Handle, c_char_p]),
        "rasm_attach_entity": (c_int32, [c_void_p, Handle, Handle, c_int32]),
        "rasm_detach_entity": (c_int32, [c_void_p, Handle]),
        "rasm_get_attachment": (c_int32, [c_void_p, Handle, POINTER(Handle), POINTER(c_int32)]),
        "rasm_get_animation_node_transform": (c_int32, [c_void_p, Handle, c_int32, POINTER(DMat4)]),
        "rasm_set_root_motion": (c_int32, [c_void_p, Handle, c_int32]),
        "rasm_take_root_motion": (c_int32, [c_void_p, Handle, POINTER(DVec3)]),
        "rasm_set_root_motion_with_turn": (c_int32, [c_void_p, Handle, c_int32]),
        "rasm_take_root_motion_with_turn": (c_int32, [c_void_p, Handle, POINTER(DVec3), POINTER(c_float * 4)]),
        "rasm_particle_emitter_desc_init": (c_int32, [POINTER(ParticleEmitterDesc), c_uint32]),
        "rasm_create_particle_emitter": (c_int32, [c_void_p, Handle, POINTER(ParticleEmitterDesc), POINTER(Handle)]),
        "rasm_update_particle_emitter": (c_int32, [c_void_p, Handle, POINTER(ParticleEmitterDesc)]),
        "rasm_set_particle_emitter_transform": (c_int32, [c_void_p, Handle, POINTER(Transform)]),
        "rasm_get_particle_emitter": (c_int32, [c_void_p, Handle, POINTER(ParticleEmitterDesc)]),
        "rasm_destroy_particle_emitter": (c_int32, [c_void_p, Handle]),
        "rasm_loaded_scene_get_emitters": (c_uint32, [c_void_p, POINTER(Handle), c_uint32]),
        "rasm_decal_desc_init": (c_int32, [POINTER(DecalDesc), c_uint32]),
        "rasm_create_decal": (c_int32, [c_void_p, Handle, POINTER(DecalDesc), POINTER(Handle)]),
        "rasm_update_decal": (c_int32, [c_void_p, Handle, POINTER(DecalDesc)]),
        "rasm_get_decal": (c_int32, [c_void_p, Handle, POINTER(DecalDesc)]),
        "rasm_destroy_decal": (c_int32, [c_void_p, Handle]),
        "rasm_set_receives_decals": (c_int32, [c_void_p, Handle, c_uint32]),
        "rasm_get_receives_decals": (c_int32, [c_void_p, Handle, POINTER(c_uint32)]),
        "rasm_loaded_scene_get_decals": (c_uint32, [c_void_p, POINTER(Handle), c_uint32]),
    }
    for name, (restype, argtypes) in signatures.items():
        function = getattr(lib, name)
        function.restype = restype
        function.argtypes = argtypes


def compile_spirv(slangc, source):
    """The swap shader's two stages as SPIR-V, compiled by slangc; each module names its entry point main."""
    stages = []
    with tempfile.TemporaryDirectory() as folder:
        path = os.path.join(folder, "swap.slang")
        with open(path, "wb") as file:
            file.write(source)
        for entry, stage in (("vertMain", "vertex"), ("fragMain", "fragment")):
            out = os.path.join(folder, stage + ".spv")
            subprocess.run([os.path.abspath(slangc), path, "-target", "spirv", "-entry", entry, "-stage", stage, "-I", SHADER_LIBRARY, "-o", out], check=True)
            with open(out, "rb") as file:
                stages.append(file.read())
    return stages


def draw_graph(lib, renderer, scene, camera, frames, errors, slangc, backend):
    """Builds a graph with a Python pass and draws its frames; the last one is copied back. Returns the graph, the
    readback and the callback's counts."""
    graph = c_void_p()
    check(lib.rasm_render_graph_create(renderer, byref(graph)) == OK, "rasm_render_graph_create", lib)

    def target(name, color, depth=0, history=False):
        desc = RenderTargetDesc()
        lib.rasm_render_target_desc_init(byref(desc), ctypes.sizeof(desc))
        desc.name = name
        desc.color_formats[0] = color
        desc.depth_format = depth
        desc.clear_color = Vec4(0.0, 0.0, 0.0, 1.0)
        if history:
            desc.width, desc.height, desc.history = 1, 1, TRUE
        else:
            desc.swapchain_scale = 1.0
        handle = lib.rasm_render_graph_create_render_target(graph, byref(desc))
        check(handle.id != 0, f"the graph's target {name}", lib)
        return handle

    hdr = target(b"hdr", FORMAT_R16G16B16A16_SFLOAT, FORMAT_D32_SFLOAT)
    ldr = target(b"ldr", FORMAT_R8G8B8A8_SRGB)
    trail = target(b"trail", FORMAT_R8G8B8A8_SRGB, history=True)
    # A block-compressed format cannot be drawn into: refused before it reaches the device.
    bad = RenderTargetDesc()
    lib.rasm_render_target_desc_init(byref(bad), ctypes.sizeof(bad))
    bad.color_formats[0] = FORMAT_BC7_UNORM
    before = len(errors)
    check(lib.rasm_render_graph_create_render_target(graph, byref(bad)).id == 0, "a target of a format it cannot draw into is refused", lib)
    del errors[before:]
    # With the occlusion passes; examples/33_c_render_graph adds the scene passes without them.
    check(lib.rasm_render_graph_add_occluded_scene_passes(graph, scene, camera, hdr, None, 0, None, 0) == OK, "rasm_render_graph_add_occluded_scene_passes", lib)
    output = ViewOutput()
    lib.rasm_view_output_init(byref(output), ctypes.sizeof(output))
    output.target = ldr
    check(lib.rasm_render_graph_add_tone_map_pass(graph, hdr, camera, Handle(), byref(output)) == OK, "rasm_render_graph_add_tone_map_pass", lib)

    pipeline_desc = PipelineDesc()
    lib.rasm_pipeline_desc_init(byref(pipeline_desc), ctypes.sizeof(pipeline_desc))
    pipeline_desc.name = b"swap"
    pipeline_desc.source = SWAP_SHADER
    pipeline = lib.rasm_create_pipeline(renderer, byref(pipeline_desc))
    check(pipeline.id != 0, "rasm_create_pipeline from Slang source", lib)
    if backend != "vulkan":
        # SPIR-V is for Vulkan alone: another backend refuses it before the device reads the bytes.
        words = ctypes.create_string_buffer(20)
        refused = PipelineDesc()
        lib.rasm_pipeline_desc_init(byref(refused), ctypes.sizeof(refused))
        refused.vertex = ShaderStage(None, ctypes.cast(words, c_void_p), len(words))
        refused.fragment = refused.vertex
        before = len(errors)
        check(lib.rasm_create_pipeline(renderer, byref(refused)).id == 0 and b"only the Vulkan backend takes SPIR-V" in lib.rasm_get_last_error(),
              "SPIR-V is refused on another backend than Vulkan", lib)
        del errors[before:]
    elif slangc:
        # The same shader from SPIR-V: the pass draws with this one, so the picture checks the SPIR-V path.
        vertex, fragment = compile_spirv(slangc, SWAP_SHADER)
        spirv = (ctypes.create_string_buffer(vertex, len(vertex)), ctypes.create_string_buffer(fragment, len(fragment)))
        lib.rasm_pipeline_desc_init(byref(pipeline_desc), ctypes.sizeof(pipeline_desc))
        pipeline_desc.name = b"swap_spirv"
        pipeline_desc.vertex = ShaderStage(None, ctypes.cast(spirv[0], c_void_p), len(vertex))
        pipeline_desc.fragment = ShaderStage(None, ctypes.cast(spirv[1], c_void_p), len(fragment))
        pipeline = lib.rasm_create_pipeline(renderer, byref(pipeline_desc))
        check(pipeline.id != 0, "rasm_create_pipeline from SPIR-V", lib)

    counts = {"frames": 0, "history": 0, "commands": 0, "refused": 0}
    state = {"last": 0, "kept": None}

    def swap(user_data, commands):
        # A Python exception stops in ctypes, which prints it: nothing reaches RASM.
        written = lib.rasm_get_render_target_color(renderer, trail, 0)
        previous = lib.rasm_get_previous_render_target_color(renderer, trail, 0)
        if written.id == previous.id or (counts["frames"] > 0 and previous.id != state["last"]):
            counts["history"] += 1
        state["last"] = written.id
        if counts["frames"] == 0:
            before = len(errors)
            lib.rasm_render(renderer, scene, camera)
            if len(errors) == before + 1 and b"recording" in lib.rasm_get_last_error():
                counts["refused"] += 1
            # A command that does not fit is refused, not recorded: a timer never begun, a scissor off the target.
            if lib.rasm_cmd_end_gpu_timer(commands, 5) == ERROR_INVALID_ARGUMENT:
                counts["refused"] += 1
            if lib.rasm_cmd_set_scissor(commands, -1, 0, 8, 8) == ERROR_INVALID_ARGUMENT:
                counts["refused"] += 1
            del errors[before:]
        counts["frames"] += 1
        state["kept"] = commands
        source = lib.rasm_get_bindless_texture_index(renderer, lib.rasm_get_render_target_color(renderer, ldr, 0))
        push = (c_uint32 * 4)(source, 0, 0, 0)
        if (source == INVALID_INDEX or lib.rasm_cmd_bind_pipeline(commands, pipeline) != OK or
                lib.rasm_cmd_push_constants(commands, push, ctypes.sizeof(push), 0) != OK or lib.rasm_cmd_draw(commands, 3, 1) != OK):
            counts["commands"] += 1

    # The callback object must live as long as the graph: it is kept in the returned counts' closure below.
    callback = PassCallback(swap)
    resources = (PassResource * 4)(PassResource(PASS_ACCESS_READ_RENDER_TARGET, 0, ldr.id),
                                   PassResource(PASS_ACCESS_READ_PREVIOUS_RENDER_TARGET, 0, trail.id),
                                   PassResource(PASS_ACCESS_WRITE_RENDER_TARGET, 0, trail.id),
                                   PassResource(PASS_ACCESS_WRITE_SWAPCHAIN, 0, 0))
    # A pass writes one target: the history target in a pass of its own, the window in the swap pass.
    trail_pass = PassDesc()
    lib.rasm_pass_desc_init(byref(trail_pass), ctypes.sizeof(trail_pass))
    trail_pass.name = b"Trail"
    trail_pass.type = PASS_TYPE_GRAPHICS
    trail_resources = (PassResource * 2)(resources[1], resources[2])
    trail_pass.resources = trail_resources
    trail_pass.resource_count = 2
    check(lib.rasm_render_graph_add_pass(graph, byref(trail_pass)) == OK, "the Trail pass", lib)
    swap_resources = (PassResource * 3)(resources[0], PassResource(PASS_ACCESS_READ_RENDER_TARGET, 0, trail.id), resources[3])
    swap_pass = PassDesc()
    lib.rasm_pass_desc_init(byref(swap_pass), ctypes.sizeof(swap_pass))
    swap_pass.name = b"Swap"
    swap_pass.type = PASS_TYPE_GRAPHICS
    swap_pass.resources = swap_resources
    swap_pass.resource_count = 3
    swap_pass.execute = callback
    check(lib.rasm_render_graph_add_pass(graph, byref(swap_pass)) == OK, "the Swap pass with a Python callback", lib)
    check(lib.rasm_render_graph_compile(graph) == OK, "rasm_render_graph_compile", lib)

    # A graph that cannot compile (its pass reads what it draws to) logs that once, and every call on it says it failed.
    broken = c_void_p()
    check(lib.rasm_render_graph_create(renderer, byref(broken)) == OK, "a second graph", lib)
    broken_resources = (PassResource * 2)(PassResource(PASS_ACCESS_READ_RENDER_TARGET, 0, trail.id), resources[2])
    trail_pass.resources = broken_resources
    check(lib.rasm_render_graph_add_pass(broken, byref(trail_pass)) == OK, "a pass that reads its own target", lib)
    before = len(errors)
    for attempt in range(1, BROKEN_GRAPH_FRAMES + 1):
        check(lib.rasm_render_graph_compile(broken) == ERROR_FAILED, f"a broken graph's compile fails, call {attempt}", lib)
        check(lib.rasm_render_graph_execute(broken, camera) == ERROR_FAILED, f"a broken graph's execute fails, call {attempt}", lib)
    check(len(errors) == before + 1, "a broken graph logs its error once", lib)
    del errors[before:]
    lib.rasm_render_graph_destroy(broken)

    readback = Handle()
    for frame in range(1, frames + 1):
        if frame == frames:
            readback = lib.rasm_read_frame(renderer, 0)
        # The first frame's callback made a call that was refused, so that frame reports the error.
        expected = ERROR_FAILED if frame == 1 else OK
        check(lib.rasm_render_graph_execute(graph, camera) == expected, f"rasm_render_graph_execute, frame {frame}", lib)
    # The commands handle of a callback that returned is refused.
    before = len(errors)
    if lib.rasm_cmd_draw(state["kept"], 3, 1) != ERROR_INVALID_ARGUMENT or b"only inside the pass callback" not in lib.rasm_get_last_error():
        counts["commands"] += 1
    del errors[before:]
    counts["callback"] = callback
    return graph, readback, counts


class ImVec2(Structure):
    _fields_ = [("x", c_float), ("y", c_float)]


def load_cimgui(path):
    """cimgui's functions that the UI callback calls: its own copy of Dear ImGui, which knows no context yet."""
    if sys.platform == "win32":
        os.add_dll_directory(os.path.dirname(os.path.abspath(path)))
    imgui = ctypes.CDLL(os.path.abspath(path))
    signatures = {
        "igGetVersion": (c_char_p, []),
        "igGetCurrentContext": (c_void_p, []),
        "igSetCurrentContext": (None, [c_void_p]),
        "igSetAllocatorFunctions": (None, [c_void_p, c_void_p, c_void_p]),
        "igSetNextWindowPos": (None, [ImVec2, c_int32, ImVec2]),
        "igSetNextWindowSize": (None, [ImVec2, c_int32]),
        "igBegin": (c_bool, [c_char_p, c_void_p, c_int32]),
        "igTextUnformatted": (None, [c_char_p, c_char_p]),
        "igEnd": (None, []),
    }
    for name, (restype, argtypes) in signatures.items():
        function = getattr(imgui, name)
        function.restype = restype
        function.argtypes = argtypes
    return imgui


def start_ui(lib, renderer, scene, camera, errors, imgui, window):
    """Checks the UI calls and sets a Python UI callback; with cimgui, the callback draws a window at window (x, y, w, h)."""
    number = c_uint32()
    version = lib.rasm_get_imgui_version(byref(number))
    if version is None:
        # A RASM built without Dear ImGui (RASM_IMGUI=OFF): the UI calls fail, and there is nothing to draw.
        before = len(errors)
        check(lib.rasm_set_ui_callback(renderer, UiCallback(), None) == ERROR_FAILED, "rasm_set_ui_callback fails without Dear ImGui", lib)
        del errors[before:]
        return None
    check(version == IMGUI_VERSION and number.value == 19261, f"rasm_get_imgui_version, got {version} {number.value}", lib)
    check(lib.rasm_check_imgui_layout(IMGUI_VERSION, *IMGUI_SIZES) == OK, "rasm_check_imgui_layout with Dear ImGui 1.92.6's sizes", lib)
    before = len(errors)
    check(lib.rasm_check_imgui_layout(b"1.92.5", *IMGUI_SIZES) == ERROR_FAILED and b"1.92.5 in the caller's copy" in lib.rasm_get_last_error(),
          "rasm_check_imgui_layout names another version", lib)
    check(lib.rasm_check_imgui_layout(IMGUI_VERSION, *IMGUI_SIZES[:5], 4) == ERROR_FAILED and b"ImDrawIdx is 4 bytes" in lib.rasm_get_last_error(),
          "rasm_check_imgui_layout names a 32-bit ImDrawIdx", lib)
    del errors[before:]
    context = lib.rasm_get_imgui_context(renderer)
    check(context is not None, "rasm_get_imgui_context", lib)
    if imgui:
        check(imgui.igGetVersion() == IMGUI_VERSION, f"cimgui's Dear ImGui is {imgui.igGetVersion()}", lib)
        check(imgui.igGetCurrentContext() is None, "cimgui's copy starts with no context of its own", lib)
        alloc, free, user_data = c_void_p(), c_void_p(), c_void_p()
        check(lib.rasm_get_imgui_allocator_functions(byref(alloc), byref(free), byref(user_data)) == OK and alloc.value and free.value,
              "rasm_get_imgui_allocator_functions", lib)
        imgui.igSetAllocatorFunctions(alloc, free, user_data)
        imgui.igSetCurrentContext(context)

    counts = {"frames": 0, "refused": 0}

    def draw(user_data):
        if counts["frames"] == 0:
            first = len(errors)
            lib.rasm_render(renderer, scene, camera)
            if len(errors) == first + 1 and b"recording" in lib.rasm_get_last_error():
                counts["refused"] += 1
            if lib.rasm_set_ui_callback(renderer, UiCallback(), None) == ERROR_FAILED:
                counts["refused"] += 1
            del errors[first:]
        counts["frames"] += 1
        if imgui:
            x, y, w, h = window
            imgui.igSetNextWindowPos(ImVec2(x, y), 1, ImVec2(0.0, 0.0))
            imgui.igSetNextWindowSize(ImVec2(w, h), 1)
            if imgui.igBegin(b"Python", None, 0):
                imgui.igTextUnformatted(b"cimgui from ctypes", None)
            imgui.igEnd()

    # The callback object must live as long as it is set: it is kept in the returned counts.
    counts["callback"] = UiCallback(draw)
    check(lib.rasm_set_ui_callback(renderer, counts["callback"], None) == OK, "rasm_set_ui_callback with a Python function", lib)
    return counts


def check(condition, what, lib):
    if not condition:
        error = lib.rasm_get_last_error().decode("utf-8", "replace")
        sys.exit(f"FAIL: {what}" + (f": {error}" if error else ""))


def scene_file(lib, renderer, scene, vertices, indices, quad, entity, errors):
    """Saves the scene (its quad made in code goes to a .rmesh), loads it into a new scene, draws a frame of it and
    saves it again; a hostile file is refused. Returns the loaded frame's middle pixel."""
    root = tempfile.mkdtemp(prefix="rasm_scene_")
    config = AssetLoaderConfig()
    check(lib.rasm_asset_loader_config_init(byref(config), ctypes.sizeof(config)) == OK, "rasm_asset_loader_config_init", lib)
    config.asset_root = root.encode("utf-8")
    loader = c_void_p()
    check(lib.rasm_asset_loader_create(renderer, byref(config), byref(loader)) == OK, "rasm_asset_loader_create", lib)
    loaded = c_void_p()
    try:
        # The quad is made in code: a save without its file names it and fails.
        expected = len(errors)
        check(lib.rasm_scene_save(renderer, loader, scene, b"level.rscene", None) == ERROR_FAILED, "a scene with a mesh made in code and no file is refused", lib)
        check(b"made in code" in lib.rasm_get_last_error(), "the refused save names the mesh", lib)
        del errors[expected:]

        build = c_void_p()
        check(lib.rasm_build_mesh(vertices, 4, indices, 6, None, None, byref(build)) == OK, "rasm_build_mesh", lib)
        check(lib.rasm_save_mesh_file(os.path.join(root, "quad.rmesh").encode("utf-8"), build) == OK, "rasm_save_mesh_file", lib)
        lib.rasm_mesh_build_destroy(build)
        files = (SceneMeshFile * 1)(SceneMeshFile(quad, b"quad.rmesh"))
        options = SceneSaveOptions()
        check(lib.rasm_scene_save_options_init(byref(options), ctypes.sizeof(options)) == OK, "rasm_scene_save_options_init", lib)
        options.mesh_files = files
        options.mesh_file_count = 1
        # An emitter that spawns nothing goes into the file by its desc and comes back.
        emitter_desc = ParticleEmitterDesc()
        check(lib.rasm_particle_emitter_desc_init(byref(emitter_desc), ctypes.sizeof(emitter_desc)) == OK, "rasm_particle_emitter_desc_init", lib)
        emitter_desc.rate = 0.0
        emitter_desc.capacity = 300
        saved_emitter = Handle()
        check(lib.rasm_create_particle_emitter(renderer, scene, byref(emitter_desc), byref(saved_emitter)) == OK, "rasm_create_particle_emitter", lib)
        # A decal with no texture goes into the file by its desc and comes back.
        decal_desc = DecalDesc()
        check(lib.rasm_decal_desc_init(byref(decal_desc), ctypes.sizeof(decal_desc)) == OK, "rasm_decal_desc_init", lib)
        decal_desc.priority = -3
        saved_decal = Handle()
        check(lib.rasm_create_decal(renderer, scene, byref(decal_desc), byref(saved_decal)) == OK, "rasm_create_decal", lib)
        check(lib.rasm_scene_save(renderer, loader, scene, b"level.rscene", byref(options)) == OK, "rasm_scene_save", lib)
        check(lib.rasm_destroy_particle_emitter(renderer, saved_emitter) == OK, "rasm_destroy_particle_emitter", lib)
        check(lib.rasm_destroy_decal(renderer, saved_decal) == OK, "rasm_destroy_decal", lib)

        check(lib.rasm_scene_load(renderer, loader, b"level.rscene", byref(loaded)) == OK, "rasm_scene_load", lib)
        entities = (Handle * 4)()
        cameras = (Handle * 4)()
        count = lib.rasm_loaded_scene_get_entities(loaded, entities, 4)
        check(count == 1 and lib.rasm_loaded_scene_get_cameras(loaded, cameras, 4) == 1 and lib.rasm_loaded_scene_get_lights(loaded, None, 0) == 1,
              f"the loaded scene has the quad, the camera and the sun, got {count} entities", lib)
        emitters = (Handle * 2)()
        check(lib.rasm_loaded_scene_get_emitters(loaded, emitters, 2) == 1 and emitters[0].id != 0, "rasm_loaded_scene_get_emitters", lib)
        emitter_back = ParticleEmitterDesc()
        emitter_back.size = ctypes.sizeof(emitter_back)
        check(lib.rasm_get_particle_emitter(renderer, emitters[0], byref(emitter_back)) == OK and emitter_back.capacity == 300 and emitter_back.rate == 0.0,
              "the loaded emitter has the saved desc", lib)
        decals = (Handle * 2)()
        check(lib.rasm_loaded_scene_get_decals(loaded, decals, 2) == 1 and decals[0].id != 0, "rasm_loaded_scene_get_decals", lib)
        decal_back = DecalDesc()
        decal_back.size = ctypes.sizeof(decal_back)
        check(lib.rasm_get_decal(renderer, decals[0], byref(decal_back)) == OK and decal_back.priority == -3 and decal_back.half_extents.x == 0.5,
              "the loaded decal has the saved desc", lib)
        found = lib.rasm_loaded_scene_find_entity(loaded, b"quad")
        check(found.id == entities[0].id, "rasm_loaded_scene_find_entity", lib)
        check(lib.rasm_loaded_scene_find_entity(loaded, b"nothing").id == 0, "a name the scene lacks finds nothing", lib)
        original = Transform()
        back = Transform()
        check(lib.rasm_get_transform(renderer, found, byref(back)) == OK and lib.rasm_get_transform(renderer, entity, byref(original)) == OK, "rasm_get_transform", lib)
        check((back.position.x, back.position.y, back.position.z) == (original.position.x, original.position.y, original.position.z),
              "the loaded quad's position is the saved double, bit for bit", lib)
        lib.rasm_asset_loader_wait_for_loads(loader)

        loaded_scene = lib.rasm_loaded_scene_get_scene(loaded)
        readback = Handle()
        for frame in range(SCENE_FILE_FRAMES):
            if frame == SCENE_FILE_FRAMES - 1:
                readback = lib.rasm_read_frame(renderer, 0)
            lib.rasm_render(renderer, loaded_scene, cameras[0])
        image = lib.rasm_image_create()
        try:
            check(lib.rasm_take_readback(renderer, readback, image) == OK, "rasm_take_readback of the loaded scene", lib)
            data = lib.rasm_image_get(image)
            pixels = ctypes.string_at(data.pixels, data.byte_size)
        finally:
            lib.rasm_image_destroy(image)

        check(lib.rasm_scene_save(renderer, loader, loaded_scene, b"again.rscene", byref(options)) == OK, "rasm_scene_save of the loaded scene", lib)
        with open(os.path.join(root, "level.rscene"), "rb") as first, open(os.path.join(root, "again.rscene"), "rb") as second:
            check(first.read() == second.read(), "save, load and save again give the same bytes", lib)

        # A camera's ambient occlusion: the defaults, a set and a get, and a radius of 0, which changes nothing.
        occlusion = AmbientOcclusion()
        check(lib.rasm_ambient_occlusion_init(byref(occlusion), ctypes.sizeof(occlusion)) == OK and occlusion.radius == 0.5 and occlusion.strength == 1.0,
              "rasm_ambient_occlusion_init", lib)
        occlusion.radius = 0.25
        check(lib.rasm_set_camera_ambient_occlusion(renderer, cameras[0], byref(occlusion)) == OK, "rasm_set_camera_ambient_occlusion", lib)
        occlusion.radius = 0.0
        before = len(errors)
        check(lib.rasm_set_camera_ambient_occlusion(renderer, cameras[0], byref(occlusion)) != OK, "a radius of 0 is refused", lib)
        del errors[before:]
        check(lib.rasm_get_camera_ambient_occlusion(renderer, cameras[0], byref(occlusion)) == OK and occlusion.radius == 0.25, "rasm_get_camera_ambient_occlusion", lib)

        # Its environment shadows, the same way.
        surroundings = EnvironmentShadows()
        check(lib.rasm_environment_shadows_init(byref(surroundings), ctypes.sizeof(surroundings)) == OK and surroundings.distance == 32.0 and abs(surroundings.strength - 0.8) < 1e-6,
              "rasm_environment_shadows_init", lib)
        surroundings.distance = 16.0
        check(lib.rasm_set_camera_environment_shadows(renderer, cameras[0], byref(surroundings)) == OK, "rasm_set_camera_environment_shadows", lib)
        surroundings.distance = 0.0
        before = len(errors)
        check(lib.rasm_set_camera_environment_shadows(renderer, cameras[0], byref(surroundings)) != OK, "a distance of 0 is refused", lib)
        del errors[before:]
        check(lib.rasm_get_camera_environment_shadows(renderer, cameras[0], byref(surroundings)) == OK and surroundings.distance == 16.0, "rasm_get_camera_environment_shadows", lib)

        # A camera's auto exposure: the same, and the exposure it shows before anything was measured.
        metering = AutoExposure()
        check(lib.rasm_auto_exposure_init(byref(metering), ctypes.sizeof(metering)) == OK and metering.enabled == 0 and metering.minimum == 0.125 and metering.maximum == 8.0,
              "rasm_auto_exposure_init", lib)
        metering.enabled = 1
        metering.maximum = 4.0
        check(lib.rasm_set_camera_auto_exposure(renderer, cameras[0], byref(metering)) == OK, "rasm_set_camera_auto_exposure", lib)
        check(lib.rasm_get_camera_shown_exposure(renderer, cameras[0]) == lib.rasm_get_camera_exposure(renderer, cameras[0]), "rasm_get_camera_shown_exposure", lib)
        metering.maximum = 0.0
        before = len(errors)
        check(lib.rasm_set_camera_auto_exposure(renderer, cameras[0], byref(metering)) != OK, "a maximum under the minimum is refused", lib)
        del errors[before:]
        check(lib.rasm_get_camera_auto_exposure(renderer, cameras[0], byref(metering)) == OK and metering.enabled == 1 and metering.maximum == 4.0, "rasm_get_camera_auto_exposure", lib)
        metering.enabled = 0
        check(lib.rasm_set_camera_auto_exposure(renderer, cameras[0], byref(metering)) == OK, "auto exposure goes off again", lib)

        # A camera's clip planes, through the camera and through a scene file.
        box = (ClipPlane * 9)()
        check(lib.rasm_make_clip_box(original.position, DVec3(1.0, 2.0, 3.0), Vec4(0.0, 0.0, 0.0, 1.0), box) == OK, "rasm_make_clip_box", lib)
        check(lib.rasm_set_camera_clip_planes(renderer, cameras[0], box, 6) == OK, "rasm_set_camera_clip_planes", lib)
        before = len(errors)
        check(lib.rasm_set_camera_clip_planes(renderer, cameras[0], box, 9) == ERROR_INVALID_ARGUMENT, "9 clip planes are refused", lib)
        del errors[before:]
        fill = SectionFill()
        check(lib.rasm_section_fill_init(byref(fill), ctypes.sizeof(fill)) == OK and fill.hatch_spacing == 10.0 and fill.hatch_width == 1.25, "rasm_section_fill_init", lib)
        fill.enabled = 1
        fill.hatch_spacing = 8.0
        check(lib.rasm_set_camera_section_fill(renderer, cameras[0], byref(fill)) == OK, "rasm_set_camera_section_fill", lib)
        fill.hatch_spacing = -1.0
        before = len(errors)
        check(lib.rasm_set_camera_section_fill(renderer, cameras[0], byref(fill)) != OK, "a negative hatch spacing is refused", lib)
        del errors[before:]
        check(lib.rasm_scene_save(renderer, loader, loaded_scene, b"clipped.rscene", byref(options)) == OK, "rasm_scene_save with clip planes", lib)
        clipped = c_void_p()
        check(lib.rasm_scene_load(renderer, loader, b"clipped.rscene", byref(clipped)) == OK, "rasm_scene_load with clip planes", lib)
        clipped_camera = Handle()
        planes = (ClipPlane * 2)()
        lib.rasm_loaded_scene_get_cameras(clipped, byref(clipped_camera), 1)
        check(lib.rasm_get_camera_clip_planes(renderer, clipped_camera, planes, 2) == 6 and planes[1].point.x == box[1].point.x and planes[1].normal.x == 1.0,
              "the loaded camera has the saved clip planes", lib)
        check(lib.rasm_get_camera_section_fill(renderer, clipped_camera, byref(fill)) == OK and fill.enabled == 1 and fill.hatch_spacing == 8.0,
              "the loaded camera has the saved section fill", lib)
        check(lib.rasm_destroy_loaded_scene(renderer, clipped) == OK, "rasm_destroy_loaded_scene of the clipped scene", lib)
        lib.rasm_loaded_scene_destroy(clipped)

        # A file from a user may name a path outside the asset root: the load refuses it and makes nothing.
        with open(os.path.join(root, "hostile.rscene"), "w", encoding="utf-8") as hostile:
            hostile.write('{"format": "rasm-scene", "version": 1, "meshes": [{"path": "../../secret.glb"}], "entities": [{"mesh": 0}]}')
        other = c_void_p()
        expected = len(errors)
        check(lib.rasm_scene_load(renderer, loader, b"hostile.rscene", byref(other)) == ERROR_FAILED and not other, "a path outside the asset root is refused", lib)
        check(b"leaves the asset root" in lib.rasm_get_last_error(), "the refused load says why", lib)
        # A missing asset fails the load before it makes anything; a light the renderer refuses fails it after the scene
        # and its entities were made, and they go again.
        with open(os.path.join(root, "missing.rscene"), "w", encoding="utf-8") as missing:
            missing.write('{"format": "rasm-scene", "version": 1, "meshes": [{"path": "quad.rmesh"}, {"path": "missing.glb"}]}')
        check(lib.rasm_scene_load(renderer, loader, b"missing.rscene", byref(other)) == ERROR_FAILED and not other, "a missing asset fails the load", lib)
        check(b"missing.glb" in lib.rasm_get_last_error(), "the failed load names the missing asset", lib)
        with open(os.path.join(root, "refused.rscene"), "w", encoding="utf-8") as refused:
            refused.write('{"format": "rasm-scene", "version": 1, "meshes": [{"path": "quad.rmesh"}], "entities": [{"name": "a", "mesh": 0}], '
                          '"lights": [{"type": "SPOT", "innerConeAngle": 1, "outerConeAngle": 0.5}]}')
        check(lib.rasm_scene_load(renderer, loader, b"refused.rscene", byref(other)) == ERROR_FAILED and not other, "a refused light fails the load", lib)
        check(b"nothing of it was kept" in lib.rasm_get_last_error(), "the failed load says it kept nothing", lib)
        del errors[expected:]
        check(lib.rasm_get_animation_time(renderer) == 0.0, "rasm_get_animation_time", lib)
        check(lib.rasm_destroy_loaded_scene(renderer, loaded) == OK, "rasm_destroy_loaded_scene", lib)
    finally:
        lib.rasm_loaded_scene_destroy(loaded)
        lib.rasm_asset_loader_destroy(loader)
    i = ((256 // 2) * 256 + 256 // 2) * 4
    return tuple(pixels[i:i + 3])


def tile_scenes(lib, renderer, scene, projection, eye, errors):
    """One streamer, two scenes with a cut each: a parent in one and its child in the other."""
    coarse = lib.rasm_create_scene(renderer)
    streamer = c_void_p()
    check(lib.rasm_tile_streamer_create(renderer, scene, None, byref(streamer)) == OK, "rasm_tile_streamer_create", lib)
    check(lib.rasm_tile_streamer_add_scene(streamer, coarse) == OK, "rasm_tile_streamer_add_scene", lib)
    expected = len(errors)
    check(lib.rasm_tile_streamer_add_scene(streamer, coarse) == ERROR_FAILED, "a scene is added once", lib)
    del errors[expected:]
    tiles = (Handle * 2)()
    for i in range(2):
        desc = TileDesc()
        check(lib.rasm_tile_desc_init(byref(desc), ctypes.sizeof(desc)) == OK, "rasm_tile_desc_init", lib)
        desc.radius = 100.0
        desc.geometric_error = 4.0 - 4.0 * i
        if i == 1:
            desc.parent = tiles[0]
        tiles[i] = lib.rasm_tile_streamer_create_tile(streamer, byref(desc))
        check(tiles[i].id != 0, "rasm_tile_streamer_create_tile", lib)
    # Only the coarse scene has a view, so only there is a tile's error more than 0.
    view = View()
    lib.rasm_view_init(byref(view), ctypes.sizeof(view))
    view.scene = coarse
    view.camera = lib.rasm_create_camera(renderer, byref(projection), byref(eye))
    check(lib.rasm_tile_streamer_set_views(streamer, byref(view), 1) == OK, "rasm_tile_streamer_set_views", lib)
    error = lib.rasm_tile_streamer_get_scene_tile_screen_error(streamer, coarse, tiles[0])
    check(error > 0.0 and error == lib.rasm_tile_streamer_get_scene_screen_error(streamer, coarse, DVec3(0.0, 0.0, 0.0), 100.0, 4.0), f"the coarse scene's error, got {error}", lib)
    check(lib.rasm_tile_streamer_get_scene_tile_screen_error(streamer, scene, tiles[0]) == 0.0, "no view, no error", lib)
    cuts = (TileCut * 2)()
    for i, (cut_scene, tile) in enumerate(((scene, 1), (coarse, 0))):
        cuts[i].scene = cut_scene
        cuts[i].tiles = ctypes.cast(byref(tiles, tile * ctypes.sizeof(Handle)), POINTER(Handle))
        cuts[i].tile_count = 1
    empty = TileContent()
    check(lib.rasm_tile_content_init(byref(empty), ctypes.sizeof(empty)) == OK, "rasm_tile_content_init", lib)
    loaded = 0
    for _ in range(3):
        check(lib.rasm_tile_streamer_update_cuts(streamer, cuts, 2) == OK, "rasm_tile_streamer_update_cuts", lib)
        count = c_uint32()
        to_load = lib.rasm_tile_streamer_get_tiles_to_load(streamer, byref(count))
        for i in range(count.value):
            check(lib.rasm_tile_streamer_set_tile_content(streamer, to_load[i], byref(empty)) == OK, "rasm_tile_streamer_set_tile_content", lib)
            loaded += 1
    drawn = [lib.rasm_tile_streamer_is_tile_drawn_in(streamer, s, tiles[t]) for s in (scene, coarse) for t in range(2)]
    check(loaded == 2 and drawn == [0, 1, 1, 0], f"each scene draws its own cut, got {loaded} loads and {drawn}", lib)
    lib.rasm_tile_streamer_destroy(streamer)
    check(lib.rasm_destroy_scene(renderer, coarse) == OK, "rasm_destroy_scene", lib)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("library")
    parser.add_argument("--shader-dir")
    parser.add_argument("--frames", type=int, default=8)
    parser.add_argument("--out")
    parser.add_argument("--validation", action="store_true")
    parser.add_argument("--shader-pack", help="rasm-cook's shader pack: the renderer reads its shaders instead of compiling them")
    parser.add_argument("--slangc", help="also make the pass's pipeline from SPIR-V that this slangc compiles")
    parser.add_argument("--cimgui", help="a cimgui shared library: the UI callback draws a window with it")
    parser.add_argument("--backend", choices=BACKENDS, default="default", help="what renders; the library must be built with it (default: the system's own)")
    args = parser.parse_args()

    library = os.path.abspath(args.library)
    if sys.platform == "win32":
        os.add_dll_directory(os.path.dirname(library))
    lib = ctypes.CDLL(library)
    declare(lib)
    check(lib.rasm_get_version() >> 16 == API_VERSION >> 16, "the library's major version", lib)

    # Every RASM error line, from any thread; the callback object must live as long as it is set.
    errors = []

    def on_log(user_data, level, message):
        if level >= LOG_LEVEL_ERROR:
            errors.append(message.decode("utf-8", "replace"))

    log_callback = LogCallback(on_log)
    lib.rasm_set_log_callback(log_callback, None)

    width, height = 256, 256
    config = RendererConfig()
    check(lib.rasm_renderer_config_init(byref(config), ctypes.sizeof(config)) == OK, "rasm_renderer_config_init", lib)
    config.app_name = b"ctypes_smoke"
    config.window_width = width
    config.window_height = height
    config.enable_validation = TRUE if args.validation else 0
    config.preferred_backend = BACKENDS.index(args.backend)
    check(config.shader_pack is None, "rasm_renderer_config_init's shader_pack is NULL", lib)
    check(config.shader_pack_only == 0 and config.shader_record is None, "rasm_renderer_config_init's shader_pack_only and shader_record are off", lib)
    config.cache_dir = None
    config.ui = TRUE
    if args.shader_dir:
        config.shader_dir = os.path.abspath(args.shader_dir).encode("utf-8")
    if args.shader_pack:
        config.shader_pack = os.path.abspath(args.shader_pack).encode("utf-8")
    renderer = c_void_p()
    check(lib.rasm_renderer_create(API_VERSION, byref(config), byref(renderer)) == OK, "rasm_renderer_create", lib)
    backend = BACKENDS[lib.rasm_get_backend(renderer)]
    check(backend != "default" and args.backend in ("default", backend), f"rasm_get_backend, got {backend}", lib)

    try:
        # A dropped file's path goes in and comes back; another event's is NULL.
        dropped = InputEvent()
        check(lib.rasm_input_event_init(byref(dropped), ctypes.sizeof(dropped)) == OK and dropped.path is None, "rasm_input_event_init's path is NULL", lib)
        dropped.type = 9  # RASM_INPUT_EVENT_TYPE_FILE_DROP
        dropped.path = "/scans/\u00e9t\u00e9.laz".encode("utf-8")
        check(lib.rasm_add_input_event(renderer, byref(dropped)) == OK, "rasm_add_input_event, a dropped file", lib)
        dropped.type = 7  # RASM_INPUT_EVENT_TYPE_FOCUS
        dropped.path = None
        check(lib.rasm_add_input_event(renderer, byref(dropped)) == OK, "rasm_add_input_event, the focus", lib)
        lib.rasm_poll_events(renderer)
        check(lib.rasm_get_input_event_count(renderer) == 2, "the two events come back", lib)
        read = InputEvent(size=ctypes.sizeof(InputEvent))
        check(lib.rasm_get_input_event(renderer, 0, byref(read)) == OK and read.path.decode("utf-8") == "/scans/\u00e9t\u00e9.laz", "the dropped file's path", lib)
        check(lib.rasm_get_input_event(renderer, 1, byref(read)) == OK and read.path is None, "the focus event has no path", lib)

        scene = lib.rasm_create_scene(renderer)
        # A 2 x 2 quad at z = 0, facing the camera at z = 3.
        vertices = (Vertex * 4)()
        for i, (x, y) in enumerate(((-1, -1), (1, -1), (1, 1), (-1, 1))):
            vertices[i].position = Vec3(x, y, 0.0)
            vertices[i].normal = Vec3(0.0, 0.0, 1.0)
        indices = (c_uint32 * 6)(0, 1, 2, 0, 2, 3)
        mesh = lib.rasm_create_mesh(renderer, vertices, 4, indices, 6, None)
        check(mesh.id != 0, "rasm_create_mesh", lib)

        material = lib.rasm_create_material(renderer, 0, None, 0, 0)
        desc = MaterialDesc()
        desc.size = ctypes.sizeof(desc)
        check(lib.rasm_get_material(renderer, material, byref(desc)) == OK, "rasm_get_material", lib)
        desc.params[0], desc.params[1], desc.params[2], desc.params[3] = 1.0, 0.05, 0.05, 1.0
        desc.params[4], desc.params[5] = 0.0, 0.6
        check(lib.rasm_update_material(renderer, material, byref(desc)) == OK, "rasm_update_material", lib)

        # A buffer the GPU's atomics write (gpu_atomics), off by default.
        buffer_desc = BufferDesc()
        check(lib.rasm_buffer_desc_init(byref(buffer_desc), ctypes.sizeof(buffer_desc)) == OK and buffer_desc.gpu_atomics == 0,
              "rasm_buffer_desc_init's gpu_atomics is off", lib)
        buffer_desc.byte_size = 256
        buffer_desc.gpu_atomics = TRUE
        counters = lib.rasm_create_buffer(renderer, byref(buffer_desc))
        check(counters.id != 0, "rasm_create_buffer with gpu_atomics", lib)
        check(lib.rasm_destroy_buffer(renderer, counters) == OK, "rasm_destroy_buffer", lib)

        at = Transform(DVec3(0.0, 0.0, 0.0), Vec4(0.0, 0.0, 0.0, 1.0), Vec3(1.0, 1.0, 1.0))
        entity = lib.rasm_create_entity(renderer, b"quad", mesh, material, byref(at))
        check(lib.rasm_add_entity_to_scene(renderer, scene, entity) == OK, "rasm_add_entity_to_scene", lib)

        light = LightDesc()
        lib.rasm_light_desc_init(byref(light), ctypes.sizeof(light))
        light.direction = Vec3(0.0, 0.0, -1.0)
        light.intensity = 3.0
        light.range = 0.0
        sun = lib.rasm_create_light(renderer, byref(light))
        check(lib.rasm_add_light_to_scene(renderer, scene, sun) == OK, "the light", lib)

        projection = CameraProjection()
        lib.rasm_camera_projection_init(byref(projection), ctypes.sizeof(projection))
        projection.fov_y = 45.0
        projection.aspect = width / height
        eye = Transform(DVec3(0.0, 0.0, 3.0), Vec4(0.0, 0.0, 0.0, 1.0), Vec3(1.0, 1.0, 1.0))
        camera = lib.rasm_create_camera(renderer, byref(projection), byref(eye))
        check(camera.id != 0, "rasm_create_camera", lib)
        lib.rasm_add_camera_to_scene(renderer, scene, camera)

        # Far from the origin: Paris in Earth-centred coordinates, with digits a float cannot hold. Each view draws in its
        # camera's render space, so the picture is the same as at the origin.
        paris = (4197000.123456789, 168000.987654321, 4786000.000001)

        def far(x, y, z, rotation=Vec4(0.0, 0.0, 0.0, 1.0)):
            return Transform(DVec3(paris[0] + x, paris[1] + y, paris[2] + z), rotation, Vec3(1.0, 1.0, 1.0))

        def same(a, b):
            return (a.x, a.y, a.z) == (b.x, b.y, b.z)

        placed = far(0.0, 0.0, 0.0)
        check(lib.rasm_update_transform(renderer, entity, byref(placed)) == OK, "rasm_update_transform", lib)

        # Animation playback on a mesh without clips: the structs' defaults, and calls that find nothing.
        play = AnimationPlay()
        check(lib.rasm_animation_play_init(byref(play), ctypes.sizeof(play)) == OK and play.loop == 0 and
              play.layer == 0 and play.weight == 1.0 and play.cross_fade == TRUE, "rasm_animation_play_init's defaults", lib)
        layer = AnimationLayer()
        check(lib.rasm_animation_layer_init(byref(layer), ctypes.sizeof(layer)) == OK and layer.weight == 1.0 and layer.blend == 0 and layer.mask_node == -1,
              "rasm_animation_layer_init", lib)
        state = AnimationState()
        state.size = ctypes.sizeof(state)
        check(lib.rasm_get_animation_state(renderer, entity, 0, byref(state)) == ERROR_FAILED and state.track_count == 0, "a quad plays no track", lib)
        check(lib.rasm_get_animation_node_count(renderer, mesh) == 0 and lib.rasm_find_animation_node(renderer, mesh, b"hand") == -1, "a quad has no nodes", lib)
        check(lib.rasm_get_animation_event_count(renderer) == 0, "no event before the clock moves", lib)
        # Attachments, node transforms and root motion on a quad: it has no node to attach to or to ask about.
        parent = Handle(5)
        node = c_int32(4)
        check(lib.rasm_get_attachment(renderer, entity, byref(parent), byref(node)) == ERROR_FAILED and parent.id == 0 and node.value == -1, "a quad is attached to nothing", lib)
        motion = DVec3(1.0, 2.0, 3.0)
        check(lib.rasm_take_root_motion(renderer, entity, byref(motion)) == OK and (motion.x, motion.y, motion.z) == (0.0, 0.0, 0.0), "a quad has no root motion", lib)
        turn = (c_float * 4)()
        check(lib.rasm_take_root_motion_with_turn(renderer, entity, byref(motion), byref(turn)) == OK and tuple(turn) == (0.0, 0.0, 0.0, 1.0), "a quad has no root turn", lib)
        sky = Sky()
        check(lib.rasm_sky_init(byref(sky), ctypes.sizeof(sky)) == OK and sky.sun_intensity == 3.0 and sky.sun_disk == 1, "rasm_sky_init", lib)
        atmosphere = Handle()
        check(lib.rasm_create_sky(renderer, byref(sky), byref(atmosphere)) == OK and atmosphere.id != 0, "rasm_create_sky", lib)
        sky.sun_direction = Vec3(1.0, 0.05, 0.0)
        check(lib.rasm_update_sky(renderer, atmosphere, byref(sky)) == OK, "rasm_update_sky", lib)
        daylight = Vec3()
        check(lib.rasm_get_sun_color(byref(sky), byref(daylight)) == OK and daylight.x > 4.0 * daylight.z > 0.0, "a low sun is red", lib)
        sky.haze = -1.0
        before = len(errors)
        check(lib.rasm_update_sky(renderer, atmosphere, byref(sky)) != OK, "a negative haze is refused", lib)
        del errors[before:]
        check(lib.rasm_get_sky(renderer, atmosphere, byref(sky)) == OK and sky.haze == 1.0, "rasm_get_sky", lib)
        check(lib.rasm_destroy_environment(renderer, atmosphere) == OK, "rasm_destroy_environment", lib)
        fog = SceneFog()
        check(lib.rasm_scene_fog_init(byref(fog), ctypes.sizeof(fog)) == OK and fog.visibility == 1000.0 and fog.from_sky == 1, "rasm_scene_fog_init", lib)
        fog.visibility = 0.0
        before = len(errors)
        check(lib.rasm_set_scene_fog(renderer, scene, byref(fog)) != OK, "a visibility of 0 is refused", lib)
        del errors[before:]
        fog.visibility = 200.0
        check(lib.rasm_set_scene_fog(renderer, scene, byref(fog)) == OK, "rasm_set_scene_fog", lib)
        check(lib.rasm_detach_entity(renderer, entity) == OK, "detaching an entity that is not attached", lib)
        expected = len(errors)
        check(lib.rasm_play_animation(renderer, entity, byref(play)) == ERROR_FAILED, "a quad has no clip to play", lib)
        step = AnimationEvent(0.5, 7)
        check(lib.rasm_set_animation_events(renderer, mesh, 0, byref(step), 1) == ERROR_FAILED, "a quad has no clip to hear", lib)
        play.layer = 4
        check(lib.rasm_play_animation(renderer, entity, byref(play)) == ERROR_FAILED, "layer 4 is past RASM_MAX_ANIMATION_LAYERS", lib)
        world = DMat4()
        check(lib.rasm_get_animation_node_transform(renderer, entity, 0, byref(world)) == ERROR_FAILED, "a quad has no node 0", lib)
        check(lib.rasm_attach_entity(renderer, entity, entity, 0) == ERROR_FAILED, "an entity is not its own parent", lib)
        del errors[expected:]
        back = Transform()
        check(lib.rasm_get_transform(renderer, entity, byref(back)) == OK and same(back.position, placed.position),
              "the entity's position comes back bit for bit", lib)
        # Particles: an emitter far from the origin, by its desc, read back bit for bit, moved, and gone.
        emitter_desc = ParticleEmitterDesc()
        check(lib.rasm_particle_emitter_desc_init(byref(emitter_desc), ctypes.sizeof(emitter_desc)) == OK and emitter_desc.capacity == 1024 and
              emitter_desc.node == -1 and emitter_desc.random_rotation == TRUE and emitter_desc.flipbook_columns == 1, "rasm_particle_emitter_desc_init", lib)
        emitter_desc.transform = placed
        emitter_desc.blend = 2
        emitter_desc.collision = 1
        emitter = Handle()
        check(lib.rasm_create_particle_emitter(renderer, scene, byref(emitter_desc), byref(emitter)) == OK and emitter.id != 0, "rasm_create_particle_emitter", lib)
        emitter_back = ParticleEmitterDesc()
        emitter_back.size = ctypes.sizeof(emitter_back)
        check(lib.rasm_get_particle_emitter(renderer, emitter, byref(emitter_back)) == OK and same(emitter_back.transform.position, placed.position) and
              emitter_back.blend == 2 and emitter_back.collision == 1, "the emitter's desc comes back, its position bit for bit", lib)
        emitter_desc.capacity = 300
        check(lib.rasm_update_particle_emitter(renderer, emitter, byref(emitter_desc)) == OK, "rasm_update_particle_emitter", lib)
        check(lib.rasm_set_particle_emitter_transform(renderer, emitter, byref(far(1.0, 0.0, 0.0))) == OK, "rasm_set_particle_emitter_transform", lib)
        expected_errors = len(errors)
        emitter_desc.shape = 9
        check(lib.rasm_update_particle_emitter(renderer, emitter, byref(emitter_desc)) == ERROR_INVALID_ARGUMENT, "shape 9 is past RASM_PARTICLE_SHAPE_MESH", lib)
        del errors[expected_errors:]
        check(lib.rasm_destroy_particle_emitter(renderer, emitter) == OK, "rasm_destroy_particle_emitter", lib)
        check(lib.rasm_get_particle_emitter(renderer, emitter, byref(emitter_back)) == ERROR_FAILED, "a destroyed emitter has no desc", lib)
        # Decals: one far from the origin, read back bit for bit, changed, and gone; the quad's setting.
        decal_desc = DecalDesc()
        check(lib.rasm_decal_desc_init(byref(decal_desc), ctypes.sizeof(decal_desc)) == OK and decal_desc.opacity == 1.0 and decal_desc.fade_end == 0.0 and
              decal_desc.rotation.w == 1.0 and decal_desc.tint.w == 1.0, "rasm_decal_desc_init", lib)
        decal_desc.position = placed.position
        decal = Handle()
        check(lib.rasm_create_decal(renderer, scene, byref(decal_desc), byref(decal)) == OK and decal.id != 0, "rasm_create_decal", lib)
        decal_back = DecalDesc()
        decal_back.size = ctypes.sizeof(decal_back)
        check(lib.rasm_get_decal(renderer, decal, byref(decal_back)) == OK and same(decal_back.position, placed.position),
              "the decal's desc comes back, its position bit for bit", lib)
        decal_desc.priority = 4
        check(lib.rasm_update_decal(renderer, decal, byref(decal_desc)) == OK, "rasm_update_decal", lib)
        expected_errors = len(errors)
        decal_desc.half_extents.x = 0.0
        check(lib.rasm_update_decal(renderer, decal, byref(decal_desc)) == ERROR_FAILED, "a decal box of no width is refused", lib)
        check(lib.rasm_set_receives_decals(renderer, entity, 3) == ERROR_INVALID_ARGUMENT, "3 is past RASM_DECAL_RECEIVE_OFF", lib)
        del errors[expected_errors:]
        receives = c_uint32(0)
        check(lib.rasm_get_receives_decals(renderer, entity, byref(receives)) == OK and receives.value == TRUE, "a quad takes decals", lib)
        check(lib.rasm_set_receives_decals(renderer, entity, 2) == OK and lib.rasm_get_receives_decals(renderer, entity, byref(receives)) == OK and
              receives.value == 0, "rasm_set_receives_decals OFF", lib)
        check(lib.rasm_set_receives_decals(renderer, entity, 0) == OK, "rasm_set_receives_decals AUTO", lib)
        check(lib.rasm_destroy_decal(renderer, decal) == OK, "rasm_destroy_decal", lib)
        check(lib.rasm_get_decal(renderer, decal, byref(decal_back)) == ERROR_FAILED, "a destroyed decal has no desc", lib)
        eye_far = far(0.0, 0.0, 3.0)
        check(lib.rasm_set_camera_transform(renderer, camera, byref(eye_far)) == OK, "rasm_set_camera_transform", lib)
        check(lib.rasm_get_camera_transform(renderer, camera, byref(back)) == OK and same(back.position, eye_far.position),
              "the camera's position comes back bit for bit", lib)
        lamp_desc = LightDesc()
        lib.rasm_light_desc_init(byref(lamp_desc), ctypes.sizeof(lamp_desc))
        lamp_desc.type = 1
        lamp = lib.rasm_create_light(renderer, byref(lamp_desc))
        lamp_at = DVec3(paris[0] + 1.0, paris[1], paris[2] + 2.0)
        lamp_desc.position = lamp_at
        check(lib.rasm_update_light(renderer, lamp, byref(lamp_desc)) == OK, "rasm_update_light", lib)
        lamp_back = LightDesc()
        lamp_back.size = ctypes.sizeof(lamp_back)
        check(lib.rasm_get_light(renderer, lamp, byref(lamp_back)) == OK and same(lamp_back.position, lamp_at),
              "the light's position comes back bit for bit", lib)
        render = lib.rasm_to_render_position(lamp_at, eye_far.position)
        check((render.x, render.y, render.z) == (1.0, 0.0, -1.0), f"rasm_to_render_position, got {render.x} {render.y} {render.z}", lib)
        # A struct passed and returned by value: +Y turned to +X is a quarter turn about -Z.
        turn = lib.rasm_get_glyph_orientation(Vec3(1.0, 0.0, 0.0))
        check(abs(turn.z + 0.70710678) < 1e-6 and abs(turn.w - 0.70710678) < 1e-6, f"rasm_get_glyph_orientation, got {turn.x} {turn.y} {turn.z} {turn.w}", lib)

        # Every element has the size of the first: the library steps through the array by it.
        views = (View * 2)()
        for view in views:
            lib.rasm_view_init(byref(view), ctypes.sizeof(view))
            view.scene = scene
            view.camera = camera
        # A view is a camera and an output: the small one needs a camera of its own.
        views[1].camera = lib.rasm_create_camera(renderer, byref(projection), byref(eye))
        check(views[1].camera.id != 0, "the second camera", lib)
        check(lib.rasm_set_camera_transform(renderer, views[1].camera, byref(eye_far)) == OK, "the second camera, far", lib)
        views[1].rect = ViewRect(0.75, 0.0, 0.25, 0.25)
        # Both views draw the sun's shadow, each fitted to its own camera, into one set of maps in turn.
        shadows = (ShadowDesc * 5)()
        for shadow in shadows:
            check(lib.rasm_shadow_desc_init(byref(shadow), ctypes.sizeof(shadow)) == OK, "rasm_shadow_desc_init", lib)
            shadow.light = sun
            shadow.cascade_count = 2
            shadow.map_size = 512
        for view in views:
            view.shadow_count = 1
            view.shadows = shadows
        # More shadows than RASM_MAX_VIEW_SHADOWS are refused before anything is drawn.
        expected = len(errors)
        views[0].shadow_count = 5
        check(lib.rasm_render_views(renderer, views, 2) == ERROR_INVALID_ARGUMENT, "a view with 5 shadows is refused", lib)
        check(b"RASM_MAX_VIEW_SHADOWS" in lib.rasm_get_last_error(), "the refused shadows say why", lib)
        del errors[expected:]
        views[0].shadow_count = 1

        # The debug toggles go and come back, and the inspection keeps its own copy of the target's name.
        check(lib.rasm_set_debug_view(renderer, 1) == OK and lib.rasm_get_debug_view(renderer) == 1, "rasm_set_debug_view NORMALS", lib)
        check(lib.rasm_set_debug_view(renderer, 0) == OK and lib.rasm_get_debug_view(renderer) == 0, "rasm_set_debug_view NONE", lib)
        check(lib.rasm_set_culling_frozen(renderer, TRUE) == OK and lib.rasm_set_culling_frozen(renderer, 0) == OK, "rasm_set_culling_frozen", lib)
        path = lib.rasm_get_meshlet_path(renderer)
        check(lib.rasm_set_meshlet_path(renderer, path) == OK and lib.rasm_get_meshlet_path(renderer) == path, "rasm_set_meshlet_path", lib)
        inspection = Inspection()
        check(lib.rasm_inspection_init(byref(inspection), ctypes.sizeof(inspection)) == OK, "rasm_inspection_init", lib)
        name = ctypes.create_string_buffer(b"scene_hdr")
        inspection.target = ctypes.cast(name, c_char_p)
        inspection.exposure = 2.0
        check(lib.rasm_set_inspection(renderer, byref(inspection)) == OK, "rasm_set_inspection", lib)
        name.value = b"changed"
        back = Inspection()
        lib.rasm_inspection_init(byref(back), ctypes.sizeof(back))
        buffer = ctypes.create_string_buffer(6)
        length = lib.rasm_get_inspection(renderer, byref(back), buffer, 6)
        check(length == 9 and buffer.value == b"scene" and back.exposure == 2.0, f"rasm_get_inspection, got {length} {buffer.value} {back.exposure}", lib)
        inspection.target = None
        check(lib.rasm_set_inspection(renderer, byref(inspection)) == OK, "rasm_set_inspection of nothing", lib)

        # A Python UI callback, drawing with cimgui when given one, in the bottom-left corner.
        imgui = load_cimgui(args.cimgui) if args.cimgui else None
        ui_window = (8.0, height - 72.0, 150.0, 60.0)
        ui_checks = start_ui(lib, renderer, scene, camera, errors, imgui, ui_window)
        if ui_checks is None:
            imgui = None

        # Frame N - 1 is one view through rasm_render, frame N two through rasm_render_views.
        single_readback = Handle()
        readback = Handle()
        for frame in range(1, args.frames + 1):
            check(lib.rasm_running(renderer) == TRUE, f"the renderer stopped at frame {frame}", lib)
            if frame == args.frames - 1:
                single_readback = lib.rasm_read_frame(renderer, 0)
                check(single_readback.id != 0, "rasm_read_frame", lib)
            if frame == args.frames:
                readback = lib.rasm_read_frame(renderer, 0)
                check(readback.id != 0, "rasm_read_frame", lib)
                check(lib.rasm_render_views(renderer, views, 2) == OK, "rasm_render_views", lib)
            else:
                lib.rasm_render(renderer, scene, camera)

        tile_scenes(lib, renderer, scene, projection, eye, errors)
        loaded_center = scene_file(lib, renderer, scene, vertices, indices, mesh, entity, errors)
        graph, graph_readback, graph_checks = draw_graph(lib, renderer, scene, camera, args.frames, errors, args.slangc, backend)
        image = lib.rasm_image_create()
        try:
            check(lib.rasm_take_readback(renderer, graph_readback, image) == OK, "rasm_take_readback of the graph's frame", lib)
            data = lib.rasm_image_get(image)
            graph_pixels = ctypes.string_at(data.pixels, data.byte_size)
            check(lib.rasm_take_readback(renderer, single_readback, image) == OK, "rasm_take_readback", lib)
            data = lib.rasm_image_get(image)
            single_pixels = ctypes.string_at(data.pixels, data.byte_size)
            check(lib.rasm_take_readback(renderer, readback, image) == OK, "rasm_take_readback", lib)
            data = lib.rasm_image_get(image)
            check(data.width == width and data.height == height and data.byte_size == width * height * 4, "the image's size", lib)
            pixels = ctypes.string_at(data.pixels, data.byte_size)
            if args.out:
                check(lib.rasm_image_write_png(image, os.path.abspath(args.out).encode("utf-8")) == OK, "rasm_image_write_png", lib)
        finally:
            lib.rasm_image_destroy(image)
        if ui_checks is not None:
            check(lib.rasm_set_ui_callback(renderer, UiCallback(), None) == OK, "rasm_set_ui_callback(NULL) removes it", lib)
    finally:
        lib.rasm_renderer_destroy(renderer)
    if imgui:
        # The context went with the renderer.
        imgui.igSetCurrentContext(None)
    # The renderer took its graph's passes with it: calls on the graph fail, and destroying it frees it.
    expected = len(errors)
    check(lib.rasm_render_graph_compile(graph) == ERROR_INVALID_ARGUMENT, "a graph whose renderer was destroyed refuses calls", lib)
    check(b"renderer was destroyed" in lib.rasm_get_last_error(), "a detached graph says why", lib)
    lib.rasm_render_graph_destroy(graph)
    del errors[expected:]
    lib.rasm_set_log_callback(LogCallback(), None)

    def pixel(x, y, image=None):
        i = (y * width + x) * 4
        return tuple((pixels if image is None else image)[i:i + 3])

    center = pixel(width // 2, height // 2)
    small = pixel(width * 7 // 8, height // 8)
    corner = pixel(2, 2)
    print(f"center {center}, small view {small}, corner {corner}")
    check(center[0] > center[1] + 50 and center[0] > center[2] + 50, f"the middle is red, got {center}", lib)
    check(small[0] > small[1] + 50 and small[0] > small[2] + 50, f"the small view's middle is red, got {small}", lib)
    single = pixel(width // 2, height // 2, single_pixels)
    check(single[0] > single[1] + 50 and single[0] > single[2] + 50, f"rasm_render's middle is red, got {single}", lib)
    check(sum(abs(a - b) for a, b in zip(center, corner)) > 60, f"the corner is background, got {corner}", lib)
    print(f"loaded scene center {loaded_center}")
    check(loaded_center[0] > loaded_center[1] + 50 and loaded_center[0] > loaded_center[2] + 50, f"the loaded scene's middle is red, got {loaded_center}", lib)
    swapped = pixel(width // 2, height // 2, graph_pixels)
    print(f"graph frame center {swapped}, {graph_checks['frames']} Python pass callbacks")
    check(swapped[2] > swapped[1] + 50 and swapped[2] > swapped[0] + 50, f"the Python pass swapped red and blue, got {swapped}", lib)
    check(graph_checks["frames"] >= 2 and graph_checks["history"] == 0 and graph_checks["commands"] == 0, f"the pass callback's checks: {graph_checks['history']} history, {graph_checks['commands']} command errors", lib)
    check(graph_checks["refused"] == 3, f"a call that starts a frame, and commands that do not fit, are refused in a pass callback: {graph_checks['refused']} of 3", lib)
    # Every frame ran the UI callback: the frames above, the loaded scene's and the graphs'.
    if ui_checks is not None:
        print(f"{ui_checks['frames']} Python UI callbacks" + (" drawing with cimgui" if imgui else ""))
        ui_frames = 2 * args.frames + SCENE_FILE_FRAMES + BROKEN_GRAPH_FRAMES
        check(ui_checks["frames"] == ui_frames, f"the UI callback ran {ui_checks['frames']} times in {ui_frames} frames", lib)
        check(ui_checks["refused"] == 2, f"a call that starts a frame, and rasm_set_ui_callback, are refused in the UI callback: {ui_checks['refused']} of 2", lib)
    if imgui:
        title = pixel(int(ui_window[0] + ui_window[2]) - 10, int(ui_window[1]) + 6)
        print(f"cimgui window title bar {title}")
        check(all(abs(a - b) <= 3 for a, b in zip(title, TITLE_BAR)), f"cimgui's window from Python is drawn, its title bar {title}", lib)
    check(not errors, "RASM logged errors: " + " | ".join(errors), lib)
    print(f"OK: {os.path.basename(library)} {lib.rasm_get_version() >> 16}.{lib.rasm_get_version() & 0xFFFF} "
          f"drew {args.frames} frames from Python, 6370 km from the origin")


if __name__ == "__main__":
    main()
