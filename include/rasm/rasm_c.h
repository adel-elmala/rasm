// clang-format off
#pragma once

#include <stddef.h>
#include <stdint.h>

/*
 * The RASM C API: a stable C ABI over the C++ engine, for C programs and for bindings in other languages.
 *
 * Link exactly one of the two shared libraries: rasm_c (the renderer, the Engine and the AssetLoader) or rasm_c_renderer
 * (the renderer alone: no SDL3, no file loaders, no rasm_engine_* or rasm_asset_loader_* functions). Both export the
 * same renderer functions.
 *
 * ABI rules. Within one major version the API only grows at its end: new functions, new enum constants and new struct
 * fields after the last one. Nothing is renumbered, reordered or removed. A struct that starts with `size` is read and
 * written only up to the size the caller set: on create a field past it takes its default, on update it keeps its value.
 * In an array of such structs every element has the size of the first one. A creation call takes the caller's
 * RASM_C_API_VERSION and fails when the major versions differ, or when the caller's minor version is newer.
 *
 * Handles are 64-bit ids (generation << 32 | index); 0 is invalid. Strings are UTF-8 and borrowed for the call. Pointers
 * the library returns stay valid until the call the function names. Call the renderer from one thread, as in C++. The
 * last error is per thread; the log callback can run on the loader's worker threads.
 */

// NOLINTBEGIN(readability-identifier-naming): C names, snake_case with the rasm_ prefix, as C APIs and their bindings expect
#define RASM_C_API_VERSION_MAJOR    2
#define RASM_C_API_VERSION_MINOR    10
#define RASM_C_API_VERSION          (((uint32_t)RASM_C_API_VERSION_MAJOR << 16) | (uint32_t)RASM_C_API_VERSION_MINOR)

#if defined(_WIN32)
    #if defined(RASM_C_BUILD)
        #define RASM_C_API          __declspec(dllexport)
    #else
        #define RASM_C_API          __declspec(dllimport)
    #endif
#else
    #define RASM_C_API              __attribute__((visibility("default")))
#endif

#if defined(_WIN32) && !defined(_WIN64)
    #define RASM_CALL               __cdecl
#else
    #define RASM_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t                    rasm_bool;
#define RASM_FALSE                  0u
#define RASM_TRUE                   1u

typedef int32_t                     rasm_result;
enum
{
    RASM_OK                         =  0,
    RASM_ERROR_INVALID_ARGUMENT     = -1,       /* a null pointer, a size too small, a value out of range */
    RASM_ERROR_FAILED               = -2,       /* RASM refused or failed the call and logged why: rasm_get_last_error */
    RASM_ERROR_OUT_OF_MEMORY        = -3,
    RASM_ERROR_INTERNAL             = -4,       /* an exception reached the C boundary */
    RASM_ERROR_VERSION              = -5,       /* the caller's RASM_C_API_VERSION does not match the library */
};

typedef uint32_t                    rasm_log_level;
enum
{
    RASM_LOG_LEVEL_TRACE            = 0,
    RASM_LOG_LEVEL_DEBUG            = 1,
    RASM_LOG_LEVEL_INFO             = 2,
    RASM_LOG_LEVEL_WARN             = 3,
    RASM_LOG_LEVEL_ERROR            = 4,
    RASM_LOG_LEVEL_CRITICAL         = 5,
};

typedef uint32_t                    rasm_platform_type;
enum
{
    RASM_PLATFORM_TYPE_SDL          = 0,
    RASM_PLATFORM_TYPE_HEADLESS     = 1,
    RASM_PLATFORM_TYPE_NATIVE       = 2,
};

typedef uint32_t                    rasm_native_window_type;
enum
{
    RASM_NATIVE_WINDOW_TYPE_NONE    = 0,
    RASM_NATIVE_WINDOW_TYPE_WINDOWS = 1,
    RASM_NATIVE_WINDOW_TYPE_X11     = 2,
    RASM_NATIVE_WINDOW_TYPE_XCB     = 3,
    RASM_NATIVE_WINDOW_TYPE_WAYLAND = 4,
    RASM_NATIVE_WINDOW_TYPE_METAL   = 5,
    RASM_NATIVE_WINDOW_TYPE_CANVAS  = 6,                                       /* a web page's canvas; the window is its CSS selector, a const char* */
};

typedef uint32_t                    rasm_backend;
enum
{
    RASM_BACKEND_VULKAN             = 0,
    RASM_BACKEND_DX12               = 1,
    RASM_BACKEND_METAL              = 2,
    RASM_BACKEND_WEBGPU             = 3,
    RASM_BACKEND_DEFAULT            = 4,                                       /* the system's own: Metal on a Mac, Vulkan on Windows and Linux (2.9); rasm_get_backend says which runs */
};

typedef uint32_t                    rasm_format;
enum
{
    RASM_FORMAT_UNKNOWN             = 0,
    RASM_FORMAT_R8G8B8A8_UNORM      = 1,
    RASM_FORMAT_R8G8B8A8_SRGB       = 2,
    RASM_FORMAT_B8G8R8A8_SRGB       = 3,
    RASM_FORMAT_B8G8R8A8_UNORM      = 4,
    RASM_FORMAT_R8G8B8_UNORM        = 5,
    RASM_FORMAT_R16G16B16A16_SFLOAT = 6,
    RASM_FORMAT_R32G32B32_SFLOAT    = 7,
    RASM_FORMAT_R32G32B32A32_SFLOAT = 8,
    RASM_FORMAT_D24_UNORM_S8_UINT   = 9,
    RASM_FORMAT_D32_SFLOAT          = 10,
    RASM_FORMAT_D32_SFLOAT_S8_UINT  = 11,
    RASM_FORMAT_R32G32_SFLOAT       = 12,
    RASM_FORMAT_U16_UINT            = 13,
    RASM_FORMAT_U32_UINT            = 14,
    RASM_FORMAT_BC4_UNORM           = 15,
    RASM_FORMAT_BC5_UNORM           = 16,
    RASM_FORMAT_BC7_UNORM           = 17,
    RASM_FORMAT_BC7_SRGB            = 18,
    RASM_FORMAT_ASTC_4X4_UNORM      = 19,
    RASM_FORMAT_ASTC_4X4_SRGB       = 20,
    RASM_FORMAT_ETC2_R8G8B8A8_UNORM = 21,
    RASM_FORMAT_ETC2_R8G8B8A8_SRGB  = 22,
    RASM_FORMAT_EAC_R11_UNORM       = 23,
    RASM_FORMAT_EAC_R11G11_UNORM    = 24,
    RASM_FORMAT_R16G16_SFLOAT       = 25,
    RASM_FORMAT_R16_UNORM           = 26,       /* a terrain tile's heights */
    RASM_FORMAT_R32_SFLOAT          = 27,       /* a terrain tile's heights */
    RASM_FORMAT_R8_UNORM            = 28,       /* a font's distance atlas */
    RASM_FORMAT_R32G32B32A32_UINT   = 29,       /* the pick pass's ids and positions */
    RASM_FORMAT_R16G16B16A16_UNORM  = 30,       /* a 16-bit image in a data slot */
};

typedef uint32_t                    rasm_anti_aliasing;
enum
{
    RASM_ANTI_ALIASING_NONE         = 0,
    RASM_ANTI_ALIASING_MSAA_2X      = 1,
    RASM_ANTI_ALIASING_MSAA_4X      = 2,
    RASM_ANTI_ALIASING_MSAA_8X      = 3,
    RASM_ANTI_ALIASING_TAA          = 4,
    RASM_ANTI_ALIASING_DEFAULT      = 5,
};

/* when a window shows a finished frame. Where a window lacks a mode, IMMEDIATE becomes MAILBOX and MAILBOX becomes
 * FIFO, with a warning in the log. */
typedef uint32_t                    rasm_present_mode;
enum
{
    RASM_PRESENT_MODE_FIFO          = 0,        /* vsync: a frame waits for the screen's refresh */
    RASM_PRESENT_MODE_MAILBOX       = 1,        /* at a refresh the screen takes the newest frame: no cap and no tearing */
    RASM_PRESENT_MODE_IMMEDIATE     = 2,        /* vsync off: a frame is shown at once, so the image can tear */
};

typedef uint32_t                    rasm_meshlet_path;
enum
{
    RASM_MESHLET_PATH_OFF           = 0,
    RASM_MESHLET_PATH_VERTEX_PULLING = 1,
    RASM_MESHLET_PATH_MESH_SHADERS  = 2,
    RASM_MESHLET_PATH_AUTO          = 3,
};

typedef uint32_t                    rasm_material_type;
enum
{
    RASM_MATERIAL_TYPE_PBR          = 0,
    RASM_MATERIAL_TYPE_UNLIT        = 1,
    RASM_MATERIAL_TYPE_TERRAIN      = 2,        /* a terrain tile (rasm_create_terrain_tile) */
    RASM_MATERIAL_TYPE_VECTOR       = 3,        /* lines, polygons and points (rasm_vector_*), styled by the desc's vector */
    RASM_MATERIAL_TYPE_POINTS       = 4,        /* point cloud chunks (rasm_build_point_cloud_chunk), styled by the desc's points */
    RASM_MATERIAL_TYPE_GLYPHS       = 5,        /* glyph chunks (rasm_build_glyph_chunk), shaded as PBR, colored by the desc's glyphs */
};

typedef uint32_t                    rasm_pbr_slot;
enum
{
    RASM_PBR_SLOT_ALBEDO            = 0,
    RASM_PBR_SLOT_METALLIC          = 1,
    RASM_PBR_SLOT_ROUGHNESS         = 2,
    RASM_PBR_SLOT_NORMAL            = 3,
    RASM_PBR_SLOT_OCCLUSION         = 4,
    RASM_PBR_SLOT_EMISSIVE          = 5,
};

typedef uint32_t                    rasm_pbr_param;
enum
{
    RASM_PBR_PARAM_ALBEDO           = 0,        /* 4 floats */
    RASM_PBR_PARAM_METALLIC         = 4,
    RASM_PBR_PARAM_ROUGHNESS        = 5,
    RASM_PBR_PARAM_NORMAL_SCALE     = 6,
    RASM_PBR_PARAM_OCCLUSION_STRENGTH = 7,
    RASM_PBR_PARAM_EMISSIVE_FACTOR  = 8,        /* 3 floats */
    RASM_PBR_PARAM_EMISSIVE_STRENGTH = 11,
};

typedef uint32_t                    rasm_alpha_mode;
enum
{
    RASM_ALPHA_MODE_NONE            = 0,
    RASM_ALPHA_MODE_MASK            = 1,
    RASM_ALPHA_MODE_BLEND           = 2,
};

/* how a BLEND material's draws go over what is behind them. SORTED: back to front, a draw at a time (the default,
 * for labels, UI and a few layers). WEIGHTED: weighted blended order-independent transparency, for dense see-through
 * data. ADDITIVE: its light added, in any order (glows, density and X-ray views). A GLYPHS material is always WEIGHTED,
 * a VECTOR one SORTED. */
typedef uint32_t                    rasm_blend_method;
enum
{
    RASM_BLEND_METHOD_SORTED        = 0,
    RASM_BLEND_METHOD_WEIGHTED      = 1,
    RASM_BLEND_METHOD_ADDITIVE      = 2,
};

typedef uint32_t                    rasm_light_type;
enum
{
    RASM_LIGHT_TYPE_DIRECTIONAL     = 0,
    RASM_LIGHT_TYPE_POINT           = 1,
    RASM_LIGHT_TYPE_SPOT            = 2,
};

typedef uint32_t                    rasm_projection_type;
enum
{
    RASM_PROJECTION_TYPE_PERSPECTIVE  = 0,
    RASM_PROJECTION_TYPE_ORTHOGRAPHIC = 1,
};

typedef uint32_t                    rasm_readback_format;
enum
{
    RASM_READBACK_FORMAT_RGBA8_SRGB   = 0,
    RASM_READBACK_FORMAT_RGBA32_FLOAT = 1,
};

#define RASM_MAX_VERTEX_UV_SETS     3
#define RASM_MAX_TEXTURE_SLOTS      6
#define RASM_MAX_PARAM_SLOTS        12
#define RASM_MAX_TERRAIN_CELLS      256

typedef struct rasm_renderer        rasm_renderer;
typedef struct rasm_engine          rasm_engine;
typedef struct rasm_asset_loader    rasm_asset_loader;
typedef struct rasm_image           rasm_image;

typedef struct rasm_scene           { uint64_t id; } rasm_scene;
typedef struct rasm_entity          { uint64_t id; } rasm_entity;
typedef struct rasm_mesh            { uint64_t id; } rasm_mesh;
typedef struct rasm_material        { uint64_t id; } rasm_material;
typedef struct rasm_texture         { uint64_t id; } rasm_texture;
typedef struct rasm_light           { uint64_t id; } rasm_light;
typedef struct rasm_camera          { uint64_t id; } rasm_camera;
typedef struct rasm_environment     { uint64_t id; } rasm_environment;
typedef struct rasm_readback        { uint64_t id; } rasm_readback;
typedef struct rasm_font            { uint64_t id; } rasm_font;                 /* a font's atlas on the GPU */

typedef struct rasm_vec2            { float x, y; } rasm_vec2;
typedef struct rasm_vec3            { float x, y, z; } rasm_vec3;
typedef struct rasm_vec4            { float x, y, z, w; } rasm_vec4;
typedef struct rasm_quat            { float x, y, z, w; } rasm_quat;
typedef struct rasm_mat4            { float m[16]; } rasm_mat4;                 /* column-major */
typedef struct rasm_dvec3           { double x, y, z; } rasm_dvec3;             /* a world position in doubles */

/* The position is in doubles, as the engine keeps it: precise millions of metres from the origin. */
typedef struct rasm_transform
{
    rasm_dvec3                      position;
    rasm_quat                       rotation;
    rasm_vec3                       scale;
} rasm_transform;

typedef struct rasm_native_window
{
    rasm_native_window_type         type;
    void*                           display;
    void*                           window;
    uint32_t                        pixel_width;
    uint32_t                        pixel_height;
    float                           content_scale;
} rasm_native_window;

typedef struct rasm_renderer_config
{
    uint32_t                        size;
    const char*                     app_name;
    int32_t                         window_width;
    int32_t                         window_height;
    rasm_native_window              native_window;
    rasm_bool                       enable_validation;
    rasm_bool                       enable_sync_validation;
    rasm_bool                       enable_gpu_validation;
    rasm_backend                    preferred_backend;
    const char*                     shader_dir;
    const char*                     cache_dir;
    uint32_t                        geometry_pool_vertices;
    uint32_t                        geometry_pool_colors;
    uint32_t                        geometry_pool_skins;
    uint32_t                        geometry_pool_morphs;
    uint32_t                        geometry_pool_indices;
    uint32_t                        geometry_pool_sub_meshes;
    uint32_t                        geometry_pool_meshlets;
    uint32_t                        geometry_pool_meshlet_data;
    uint32_t                        max_instances;
    uint32_t                        max_lights;
    uint32_t                        max_materials;
    uint32_t                        max_animated_entities;
    uint32_t                        animation_pool_bytes;
    uint32_t                        max_morph_weights;
    rasm_bool                       show_stats;
    float                           fixed_delta_time;
    rasm_bool                       occlusion_culling;
    rasm_bool                       mesh_lods;
    float                           lod_error_pixels;
    int32_t                         forced_lod;
    rasm_meshlet_path               meshlet_path;
    uint32_t                        max_view_meshlets;
    rasm_bool                       async_compute;
    rasm_bool                       transfer_queue;
    rasm_bool                       clustered_lighting;
    rasm_bool                       host_image_copy;
    rasm_bool                       bloom;
    rasm_bool                       ui;
    rasm_anti_aliasing              anti_aliasing;
    uint32_t                        max_bindless_textures;                     /* sampled textures at once, 16384 by default, lowered to the device's limit */
    uint32_t                        geometry_pool_points;                      /* point cloud chunks, 8 B units: a point takes 1, 0.5 more for its color and for its second scalar; lowered to the device's largest buffer */
    rasm_bool                       compute_points;                            /* small points by the compute rasterizer (up to 6 pixels at a chunk's centre and 8 at its nearest point; 4 in an orthographic view, 2 under MSAA) (RASM_TRUE by default) */
    uint32_t                        shader_threads;                            /* threads that compile shaders in the background; 0 (the default): half the hardware threads, at most 8. A cold shader cache costs about 100 MB a thread for about 1 s */
    const char*                     shader_pack;                               /* rasm-cook's shader pack (rasm-cook shaders): its shaders are read, not compiled; relative: against the library's folder; "{target}" in it is the backend's code: spirv, dxil, wgsl or msl. NULL or "": none */
    rasm_bool                       shader_pack_only;                          /* with shader_pack, every shader comes from the pack, found by its name, entry point and defines; shader_dir is not read. The pack must be this RASM's (RASM_FALSE by default) */
    const char*                     shader_record;                             /* a file: the shaders compiled from source (an application's own, made in code) are added to it at shutdown, for rasm-cook shaders --record. NULL or "": none */
    uint32_t                        max_particles;                             /* the particle pool of every emitter, 32 B each, twice, made at the first emitter; 262144 by default */
    rasm_present_mode               present_mode;                              /* RASM_PRESENT_MODE_FIFO (vsync) by default; no effect headless */
    uint32_t                        occlusion_min_draws;                       /* a view with fewer draws, a big mesh counting one per 64 meshlets, skips occlusion culling, and so does one where it hides next to nothing, for 32 frames at a time; 1024 by default, 0: never skipped */
    uint32_t                        padding0;                                  /* never read */
    rasm_bool                       ambient_occlusion;                         /* corners and contacts get less of the light from all around, found from each view's depth (RASM_FALSE by default); rasm_set_camera_ambient_occlusion sets how */
    uint32_t                        padding1;                                  /* never read */
    rasm_bool                       environment_shadows;                       /* under a roof and behind walls less of the light from all around arrives (RASM_FALSE by default); rasm_set_camera_environment_shadows sets how */
} rasm_renderer_config;

typedef struct rasm_asset_loader_config
{
    uint32_t                        size;
    const char*                     asset_root;
    uint32_t                        load_threads;
    uint64_t                        load_memory_budget;
    const char*                     cooked_root;                               /* rasm-cook's package (its rasm-cook.json): a source path loads its cooked file. NULL or "": none */
    rasm_bool                       cooked_only;                               /* with cooked_root, a path the package lacks fails instead of loading its source with a warning (RASM_FALSE by default) */
} rasm_asset_loader_config;

typedef struct rasm_engine_config
{
    uint32_t                        size;
    rasm_platform_type              platform;
    const rasm_renderer_config*     renderer;
    const rasm_asset_loader_config* loader;                                    /* NULL: the defaults */
} rasm_engine_config;

typedef struct rasm_vertex
{
    rasm_vec3                       position;
    rasm_vec3                       normal;                                    /* 0 at a triangle's three corners: lit flat, by its own plane */
    rasm_vec2                       uv[RASM_MAX_VERTEX_UV_SETS];
    rasm_vec4                       tangent;
} rasm_vertex;

typedef struct rasm_texture_transform
{
    rasm_vec2                       offset;
    float                           rotation;
    rasm_vec2                       scale;
} rasm_texture_transform;

/* a TERRAIN material's heights. A height in metres is height_offset + height_scale * sample: an R16_UNORM sample is its
 * integer (0 to 65535), an R32_SFLOAT sample its value. A power-of-two height_scale and an offset that is a multiple of
 * it give neighbouring tiles bit-equal heights on their shared edge. */
typedef struct rasm_terrain_material
{
    rasm_texture                    heights;                                   /* R16_UNORM or R32_SFLOAT, (cells + 3)^2 samples: the grid's points and a border of one */
    float                           height_scale;
    float                           height_offset;
    float                           min_height;                                /* metres: the tile's box */
    float                           max_height;
    float                           skirt;                                     /* metres the skirt hangs below the edges */
    double                          sphere_radius;                             /* 0: flat; else the tile bends down by d^2 / 2R */
} rasm_terrain_material;

/* a VECTOR material's style (VectorMaterial in C++). */
typedef uint32_t                    rasm_vector_unit;
enum
{
    RASM_VECTOR_UNIT_PIXELS         = 0,
    RASM_VECTOR_UNIT_METRES         = 1,
};

typedef uint32_t                    rasm_vector_facing;
enum
{
    RASM_VECTOR_FACING_SCREEN       = 0,        /* across the screen */
    RASM_VECTOR_FACING_GROUND       = 1,        /* in the ground's plane */
};

typedef uint32_t                    rasm_vector_depth;
enum
{
    RASM_VECTOR_DEPTH_TESTED        = 0,
    RASM_VECTOR_DEPTH_OVERLAY       = 1,        /* over everything */
};

typedef struct rasm_vector_material
{
    rasm_vec4                       color;                                     /* linear RGB and alpha */
    float                           width;                                     /* a line's width, a point's diameter, in width_unit */
    rasm_vector_unit                width_unit;
    rasm_vector_facing              facing;
    float                           dash_length;                               /* in width_unit; 0: solid */
    float                           gap_length;
    rasm_vec4                       outline_color;
    float                           outline_width;                             /* in width_unit, inside width; 0: none */
    int32_t                         draw_order;                                /* -127 to 127 */
    rasm_vector_depth               depth;
} rasm_vector_material;

/* colormaps and a POINTS material's style (PointMaterial in C++). */
#define RASM_COLORMAP_SIZE          256u        /* entries of a colormap's texture */
#define RASM_MAX_POINT_CHUNK_POINTS 65536u
#define RASM_MAX_POINT_SCALARS      3u          /* scalars of a point */

typedef uint32_t                    rasm_colormap_preset;
enum
{
    RASM_COLORMAP_VIRIDIS           = 0,
    RASM_COLORMAP_TURBO             = 1,
    RASM_COLORMAP_MAGMA             = 2,
    RASM_COLORMAP_INFERNO           = 3,
    RASM_COLORMAP_PLASMA            = 4,
    RASM_COLORMAP_CIVIDIS           = 5,
    RASM_COLORMAP_GRAY              = 6,
};

typedef uint32_t                    rasm_point_shape;
enum
{
    RASM_POINT_SHAPE_SQUARE         = 0,
    RASM_POINT_SHAPE_ROUND          = 1,
    RASM_POINT_SHAPE_SPHERE         = 2,        /* round, with the depth of a sphere */
};

typedef uint32_t                    rasm_point_size_mode;
enum
{
    RASM_POINT_SIZE_MODE_FIXED      = 0,        /* size in size_unit */
    RASM_POINT_SIZE_MODE_ADAPTIVE   = 1,        /* from size, grown where the chunk's spacing on screen leaves gaps, up to max_size pixels */
};

typedef uint32_t                    rasm_point_color_mode;
enum
{
    RASM_POINT_COLOR_MODE_COLOR     = 0,        /* the points' own colors, white without them */
    RASM_POINT_COLOR_MODE_SCALAR    = 1,        /* the points' scalars through the colormap and the range */
};

typedef struct rasm_scalar_range
{
    float                           min;
    float                           max;
    rasm_bool                       log;                                       /* both ends above 0 */
    rasm_bool                       clamp;                                     /* RASM_FALSE: values outside are not drawn */
} rasm_scalar_range;

typedef struct rasm_point_material
{
    rasm_vec4                       color;                                     /* linear, times the point's color */
    float                           size;                                      /* the diameter in size_unit, at least a pixel; 2 by default */
    rasm_vector_unit                size_unit;
    rasm_point_shape                shape;                                     /* ROUND by default */
    rasm_point_color_mode           color_mode;
    rasm_texture                    colormap;                                  /* rasm_create_colormap */
    rasm_scalar_range               range;                                     /* 0 to 1, clamped, by default */
    float                           density;                                   /* points drawn per point-size square of the chunk on screen; 2 by default, 0: all */
    rasm_point_size_mode            size_mode;                                 /* FIXED by default */
    float                           max_size;                                  /* ADAPTIVE: the largest diameter in pixels; 8 by default */
} rasm_point_material;

/* how a GLYPHS material colors its glyphs, and a VECTOR material its data lines: by their own colors, or by their
 * scalars through a colormap (rasm_create_colormap) and a range. */
typedef struct rasm_scalar_colors
{
    rasm_point_color_mode           color_mode;                                /* COLOR by default */
    rasm_texture                    colormap;
    rasm_scalar_range               range;                                     /* 0 to 1, clamped, by default */
} rasm_scalar_colors;

typedef struct rasm_material_desc
{
    uint32_t                        size;
    rasm_material_type              type;
    rasm_texture                    textures[RASM_MAX_TEXTURE_SLOTS];
    uint32_t                        tex_coords[RASM_MAX_TEXTURE_SLOTS];
    rasm_texture_transform          texture_transforms[RASM_MAX_TEXTURE_SLOTS];
    float                           params[RASM_MAX_PARAM_SLOTS];
    rasm_bool                       double_sided;
    rasm_alpha_mode                 alpha_mode;
    float                           alpha_cutoff;
    rasm_terrain_material           terrain;                                   /* TERRAIN only; textures[ALBEDO] is the imagery */
    rasm_vector_material            vector;                                    /* VECTOR only; textures[ALBEDO] is the points' icon atlas */
    rasm_font                       font;                                      /* VECTOR labels' glyphs; vector.width is the text's size, outline its halo */
    rasm_point_material             points;                                    /* POINTS only */
    rasm_scalar_colors              glyphs;                                    /* GLYPHS only */
    rasm_scalar_colors              vector_colors;                             /* VECTOR only: lines with values (rasm_vector_add_data_lines) */
    rasm_blend_method               blend_method;                              /* BLEND only; SORTED by default */
    uint32_t                        point_scalar;                              /* POINTS colored by SCALAR: which of a point's scalars; 0 by default */
    rasm_bool                       clipped;                                   /* cut by a camera's clip planes; true by default */
} rasm_material_desc;

typedef struct rasm_texture_desc
{
    uint32_t                        size;
    const char*                     name;
    uint32_t                        width;
    uint32_t                        height;
    rasm_format                     format;
} rasm_texture_desc;

typedef struct rasm_light_desc
{
    uint32_t                        size;
    rasm_light_type                 type;
    float                           intensity;
    float                           range;
    rasm_vec3                       color;
    rasm_dvec3                      position;
    rasm_vec3                       direction;
    float                           inner_cone_angle;
    float                           outer_cone_angle;
} rasm_light_desc;

typedef struct rasm_camera_projection
{
    uint32_t                        size;
    rasm_projection_type            type;
    float                           fov_y;                                     /* perspective, degrees */
    float                           aspect;
    float                           near_z;
    float                           far_z;
    float                           left;                                      /* orthographic */
    float                           right;
    float                           bottom;
    float                           top;
} rasm_camera_projection;

typedef struct rasm_scene_environment
{
    uint32_t                        size;
    rasm_environment                environment;
    float                           intensity;
    float                           rotation;
    rasm_bool                       sky;
    rasm_quat                       orientation;                               /* the environment's frame after rotation: its +Y is the sky's up */
} rasm_scene_environment;

typedef struct rasm_image_data
{
    uint32_t                        width;
    uint32_t                        height;
    rasm_readback_format            format;
    const uint8_t*                  pixels;                                    /* until the image is filled again or destroyed */
    uint64_t                        byte_size;
} rasm_image_data;

/* Windows, input, views, render targets, camera helpers, animation, stats. */

#define RASM_MAX_MESH_LODS          8
#define RASM_ALL_ANIMATION_CLIPS    0xFFFFFFFEu
#define RASM_MAX_VIEWS              32

typedef uint32_t                    rasm_key;
enum
{
    RASM_KEY_NONE                    = 0,
    RASM_KEY_A                       = 1,
    RASM_KEY_B                       = 2,
    RASM_KEY_C                       = 3,
    RASM_KEY_D                       = 4,
    RASM_KEY_E                       = 5,
    RASM_KEY_F                       = 6,
    RASM_KEY_G                       = 7,
    RASM_KEY_H                       = 8,
    RASM_KEY_I                       = 9,
    RASM_KEY_J                       = 10,
    RASM_KEY_K                       = 11,
    RASM_KEY_L                       = 12,
    RASM_KEY_M                       = 13,
    RASM_KEY_N                       = 14,
    RASM_KEY_O                       = 15,
    RASM_KEY_P                       = 16,
    RASM_KEY_Q                       = 17,
    RASM_KEY_R                       = 18,
    RASM_KEY_S                       = 19,
    RASM_KEY_T                       = 20,
    RASM_KEY_U                       = 21,
    RASM_KEY_V                       = 22,
    RASM_KEY_W                       = 23,
    RASM_KEY_X                       = 24,
    RASM_KEY_Y                       = 25,
    RASM_KEY_Z                       = 26,
    RASM_KEY_DIGIT_0                 = 27,
    RASM_KEY_DIGIT_1                 = 28,
    RASM_KEY_DIGIT_2                 = 29,
    RASM_KEY_DIGIT_3                 = 30,
    RASM_KEY_DIGIT_4                 = 31,
    RASM_KEY_DIGIT_5                 = 32,
    RASM_KEY_DIGIT_6                 = 33,
    RASM_KEY_DIGIT_7                 = 34,
    RASM_KEY_DIGIT_8                 = 35,
    RASM_KEY_DIGIT_9                 = 36,
    RASM_KEY_F1                      = 37,
    RASM_KEY_F2                      = 38,
    RASM_KEY_F3                      = 39,
    RASM_KEY_F4                      = 40,
    RASM_KEY_F5                      = 41,
    RASM_KEY_F6                      = 42,
    RASM_KEY_F7                      = 43,
    RASM_KEY_F8                      = 44,
    RASM_KEY_F9                      = 45,
    RASM_KEY_F10                     = 46,
    RASM_KEY_F11                     = 47,
    RASM_KEY_F12                     = 48,
    RASM_KEY_ESCAPE                  = 49,
    RASM_KEY_ENTER                   = 50,
    RASM_KEY_TAB                     = 51,
    RASM_KEY_BACKSPACE               = 52,
    RASM_KEY_SPACE                   = 53,
    RASM_KEY_INSERT                  = 54,
    RASM_KEY_DEL                     = 55,
    RASM_KEY_HOME                    = 56,
    RASM_KEY_END                     = 57,
    RASM_KEY_PAGE_UP                 = 58,
    RASM_KEY_PAGE_DOWN               = 59,
    RASM_KEY_LEFT                    = 60,
    RASM_KEY_RIGHT                   = 61,
    RASM_KEY_UP                      = 62,
    RASM_KEY_DOWN                    = 63,
    RASM_KEY_LEFT_SHIFT              = 64,
    RASM_KEY_RIGHT_SHIFT             = 65,
    RASM_KEY_LEFT_CTRL               = 66,
    RASM_KEY_RIGHT_CTRL              = 67,
    RASM_KEY_LEFT_ALT                = 68,
    RASM_KEY_RIGHT_ALT               = 69,
    RASM_KEY_LEFT_SUPER              = 70,
    RASM_KEY_RIGHT_SUPER             = 71,
    RASM_KEY_MENU                    = 72,
    RASM_KEY_APOSTROPHE              = 73,
    RASM_KEY_COMMA                   = 74,
    RASM_KEY_MINUS                   = 75,
    RASM_KEY_PERIOD                  = 76,
    RASM_KEY_SLASH                   = 77,
    RASM_KEY_SEMICOLON               = 78,
    RASM_KEY_EQUAL                   = 79,
    RASM_KEY_LEFT_BRACKET            = 80,
    RASM_KEY_BACKSLASH               = 81,
    RASM_KEY_RIGHT_BRACKET           = 82,
    RASM_KEY_GRAVE                   = 83,
    RASM_KEY_CAPS_LOCK               = 84,
    RASM_KEY_SCROLL_LOCK             = 85,
    RASM_KEY_NUM_LOCK                = 86,
    RASM_KEY_PRINT_SCREEN            = 87,
    RASM_KEY_PAUSE                   = 88,
    RASM_KEY_KEYPAD_0                = 89,
    RASM_KEY_KEYPAD_1                = 90,
    RASM_KEY_KEYPAD_2                = 91,
    RASM_KEY_KEYPAD_3                = 92,
    RASM_KEY_KEYPAD_4                = 93,
    RASM_KEY_KEYPAD_5                = 94,
    RASM_KEY_KEYPAD_6                = 95,
    RASM_KEY_KEYPAD_7                = 96,
    RASM_KEY_KEYPAD_8                = 97,
    RASM_KEY_KEYPAD_9                = 98,
    RASM_KEY_KEYPAD_DECIMAL          = 99,
    RASM_KEY_KEYPAD_DIVIDE           = 100,
    RASM_KEY_KEYPAD_MULTIPLY         = 101,
    RASM_KEY_KEYPAD_SUBTRACT         = 102,
    RASM_KEY_KEYPAD_ADD              = 103,
    RASM_KEY_KEYPAD_ENTER            = 104,
    RASM_KEY_KEYPAD_EQUAL            = 105,
    RASM_KEY_COUNT                   = 106,
};

typedef uint32_t                    rasm_mouse_button;
enum
{
    RASM_MOUSE_BUTTON_LEFT          = 0,
    RASM_MOUSE_BUTTON_RIGHT         = 1,
    RASM_MOUSE_BUTTON_MIDDLE        = 2,
    RASM_MOUSE_BUTTON_BACK          = 3,
    RASM_MOUSE_BUTTON_FORWARD       = 4,
};

typedef uint32_t                    rasm_input_event_type;
enum
{
    RASM_INPUT_EVENT_TYPE_NONE         = 0,
    RASM_INPUT_EVENT_TYPE_KEY          = 1,
    RASM_INPUT_EVENT_TYPE_MOUSE_BUTTON = 2,
    RASM_INPUT_EVENT_TYPE_MOUSE_MOVE   = 3,
    RASM_INPUT_EVENT_TYPE_MOUSE_WHEEL  = 4,
    RASM_INPUT_EVENT_TYPE_MOUSE_LEAVE  = 5,
    RASM_INPUT_EVENT_TYPE_TEXT         = 6,
    RASM_INPUT_EVENT_TYPE_FOCUS        = 7,
    RASM_INPUT_EVENT_TYPE_WINDOW_CLOSE = 8,
    RASM_INPUT_EVENT_TYPE_FILE_DROP    = 9,                                    /* path, x and y: a file or a folder dropped on the window */
};

#define RASM_KEY_MOD_SHIFT          1u
#define RASM_KEY_MOD_CTRL           2u
#define RASM_KEY_MOD_ALT            4u
#define RASM_KEY_MOD_SUPER          8u

typedef uint32_t                    rasm_view_toggle;
enum
{
    RASM_VIEW_TOGGLE_DEFAULT        = 0,
    RASM_VIEW_TOGGLE_OFF            = 1,
    RASM_VIEW_TOGGLE_ON             = 2,
};

typedef uint32_t                    rasm_camera_controller_type;
enum
{
    RASM_CAMERA_CONTROLLER_TYPE_TRACK_BALL = 0,
    RASM_CAMERA_CONTROLLER_TYPE_FREE_FLY   = 1,
    RASM_CAMERA_CONTROLLER_TYPE_NONE       = 2,
};

typedef uint32_t                    rasm_orbit_style;
enum
{
    RASM_ORBIT_STYLE_TURNTABLE      = 0,    /* turns around up and tilts, no roll */
    RASM_ORBIT_STYLE_ARCBALL        = 1,    /* free rotation on a virtual sphere */
};

typedef struct rasm_camera_rig          rasm_camera_rig;
typedef struct rasm_camera_input_state  rasm_camera_input_state;

typedef struct rasm_window          { uint64_t id; } rasm_window;
typedef struct rasm_render_target   { uint64_t id; } rasm_render_target;

typedef struct rasm_view_rect                                                  /* fractions of the output, from its top-left corner */
{
    float                           x;
    float                           y;
    float                           width;
    float                           height;
} rasm_view_rect;

typedef struct rasm_view_pixels
{
    uint32_t                        x;
    uint32_t                        y;
    uint32_t                        width;
    uint32_t                        height;
} rasm_view_pixels;

typedef struct rasm_input_area                                                 /* window points */
{
    float                           x;
    float                           y;
    float                           width;
    float                           height;
} rasm_input_area;

typedef struct rasm_ui_input_capture
{
    rasm_bool                       mouse;
    rasm_bool                       keyboard;
    rasm_bool                       text;
} rasm_ui_input_capture;

typedef struct rasm_window_desc
{
    uint32_t                        size;
    const char*                     title;
    uint32_t                        width;
    uint32_t                        height;
    rasm_native_window              native;
    rasm_bool                       hidden;
} rasm_window_desc;

typedef struct rasm_window_info
{
    uint32_t                        size;
    rasm_window                     window;
    void*                           platform_window;                           /* the SDL platform's SDL_Window */
    rasm_native_window              native;
    uint32_t                        width;
    uint32_t                        height;
    uint32_t                        pixel_width;
    uint32_t                        pixel_height;
    float                           content_scale;
    rasm_bool                       resized;
    rasm_bool                       minimized;
} rasm_window_info;

typedef struct rasm_input_event
{
    uint32_t                        size;
    rasm_input_event_type           type;
    rasm_window                     window;                                    /* 0: the main window */
    rasm_key                        key;
    rasm_key                        physical_key;
    rasm_bool                       down;
    rasm_bool                       repeat;
    uint32_t                        modifiers;                                 /* RASM_KEY_MOD_* */
    rasm_mouse_button               button;
    float                           x;
    float                           y;
    uint32_t                        codepoint;
    float                           dx;                                        /* a move's motion in window points; */
    float                           dy;                                        /* during a mouse grab only these move */
    const char*                     path;                                      /* a FILE_DROP's, UTF-8; NULL for other events. From rasm_get_input_event: valid until the next frame's rasm_poll_events */
} rasm_input_event;

typedef struct rasm_camera_input
{
    uint32_t                        size;
    rasm_vec2                       mouse_start;
    rasm_vec2                       mouse_end;
    float                           wheel_delta;
    float                           delta_time;
    rasm_bool                       forward;
    rasm_bool                       backward;
    rasm_bool                       left;
    rasm_bool                       right;
    rasm_vec2                       pan_start;                                 /* the pan drag, NDC */
    rasm_vec2                       pan_end;
    rasm_vec2                       pointer;                                   /* NDC, where an orthographic view zooms */
    float                           aspect;                                    /* the view's width over its height; 0: as the projection has it */
    rasm_bool                       has_point;                                 /* a perspective track ball pans and zooms at point, not at its center */
    rasm_dvec3                      point;                                     /* world space: what is under the pointer (rasm_take_camera_input) */
} rasm_camera_input;

typedef struct rasm_camera_controller
{
    uint32_t                        size;
    rasm_camera_controller_type     type;
    float                           easing_speed;
    float                           track_ball_radius;
    rasm_dvec3                      track_ball_center;
    float                           track_ball_orbit_sensitivity;
    float                           free_fly_yaw;
    float                           free_fly_pitch;
    float                           free_fly_speed;
    float                           free_fly_look_sensitivity;
    rasm_vec3                       free_fly_up;                               /* the axis yaw turns around; 0, 1, 0 by default */
    rasm_orbit_style                track_ball_style;                          /* TURNTABLE by default */
    rasm_vec3                       track_ball_up;                             /* the turntable's axis; 0, 1, 0 by default */
} rasm_camera_controller;

typedef struct rasm_view
{
    uint32_t                        size;
    rasm_scene                      scene;
    rasm_camera                     camera;
    rasm_view_rect                  rect;
    rasm_render_target              target;                                    /* set: into this view texture */
    rasm_window                     window;                                    /* without a target: this window; 0: the main one */
    rasm_view_toggle                bloom;
    rasm_anti_aliasing              anti_aliasing;
    uint32_t                        shadow_count;                              /* 0 to RASM_MAX_VIEW_SHADOWS; 0 by default */
    const struct rasm_shadow_desc*  shadows;                                   /* shadow_count shadows of lights of the scene, read during the call */
    rasm_view_toggle                ambient_occlusion;                         /* DEFAULT: the renderer config's */
    uint32_t                        padding0;                                  /* never read */
    rasm_view_toggle                environment_shadows;                       /* DEFAULT: the renderer config's */
} rasm_view;

#define RASM_MAX_COLOR_ATTACHMENTS  4
typedef struct rasm_render_target_desc
{
    uint32_t                        size;
    const char*                     name;
    uint32_t                        width;
    uint32_t                        height;
    rasm_format                     color_formats[RASM_MAX_COLOR_ATTACHMENTS]; /* the first UNKNOWN ends them; R8G8B8A8_SRGB alone by default */
    rasm_vec4                       clear_color;
    rasm_bool                       readable;
    float                           swapchain_scale;                           /* above 0, the main window's pixel size times this (not width and height), following its resizes */
    rasm_format                     depth_format;                              /* UNKNOWN by default: no depth */
    uint32_t                        samples;                                   /* per pixel, 1 (the default), 2, 4 or 8 */
    rasm_bool                       history;                                   /* a copy per frame slot, so a pass reads the frame before's */
    rasm_bool                       storage;                                   /* colors only, which compute passes write as storage images */
    rasm_bool                       cube;                                      /* depth only and square: a cube of 6 faces */
} rasm_render_target_desc;

typedef uint32_t                    rasm_animation_loop;
enum
{
    RASM_ANIMATION_LOOP_REPEAT      = 0,
    RASM_ANIMATION_LOOP_CLAMP       = 1,
    RASM_ANIMATION_LOOP_ONCE        = 2,                                       /* to the end, then fades out over fade_time and ends */
    RASM_ANIMATION_LOOP_PING_PONG   = 3,
};

typedef struct rasm_animation_play
{
    uint32_t                        size;
    uint32_t                        clip;                                      /* an index, or RASM_ALL_ANIMATION_CLIPS */
    double                          start_time;
    float                           clip_time;
    float                           speed;
    rasm_animation_loop             loop;                                      /* REPEAT by default */
    uint32_t                        layer;                                     /* < RASM_MAX_ANIMATION_LAYERS */
    float                           fade_time;                                 /* seconds of cross-fade from what the layer plays */
    float                           weight;                                    /* the track's weight in its layer, 1 by default */
    rasm_bool                       cross_fade;                                /* RASM_TRUE by default; RASM_FALSE plays beside the layer's tracks */
} rasm_animation_play;

typedef struct rasm_frame_stats
{
    uint32_t                        size;
    float                           frame_ms;
    float                           gpu_frame_ms;
    float                           upload_gpu_ms;
    uint32_t                        draws;
    uint32_t                        draws_visible;
    uint64_t                        triangles;
    uint64_t                        triangles_visible;
    uint64_t                        triangles_visible_lod0;
    uint64_t                        triangles_visible_lod;
    uint32_t                        draws_per_lod[RASM_MAX_MESH_LODS];
    uint32_t                        meshlets_visible;
    uint32_t                        meshlets_culled;
    uint32_t                        meshlet_draws_whole;
    uint32_t                        lights_global;
    uint32_t                        lights_visible;
    uint32_t                        lights_dropped;
    uint32_t                        glyphs;                                    /* glyphs of the glyph chunks culling kept, in every view */
    uint32_t                        glyphs_visible;                            /* of them, drawn */
    uint32_t                        decals_visible;                            /* decals in a view's frustum and fade distance */
    uint32_t                        decals_dropped;                            /* decals left out of a full cluster (RASM_MAX_CLUSTER_DECALS) */
    float                           cpu_work_ms;                               /* frame_ms less the CPU's waits for the GPU and the swapchain */
    float                           cpu_thread_ms;                             /* the CPU time the thread that runs the frames spent since the last frame */
} rasm_frame_stats;

typedef struct rasm_pool_stats
{
    uint32_t                        size;
    uint32_t                        entities;
    uint32_t                        meshes;
    uint32_t                        materials;
    uint32_t                        lights;
    uint32_t                        textures;
    uint32_t                        bindless_textures;
    uint64_t                        vertices;
    uint64_t                        indices;
    uint64_t                        sub_meshes;
    uint64_t                        meshlets;
    uint64_t                        instances;
    uint64_t                        animation_pool_bytes;
    uint32_t                        releases_waiting;
    uint64_t                        points;                                    /* 8 B units of geometry_pool_points */
} rasm_pool_stats;

typedef struct rasm_load_stats
{
    uint32_t                        size;
    uint32_t                        workers;
    uint32_t                        queued;
    uint32_t                        running;
    uint64_t                        decoded_bytes;
    uint64_t                        peak_decoded_bytes;
} rasm_load_stats;

/* tile streaming (TileStreamer in C++). */
typedef struct rasm_tile_streamer   rasm_tile_streamer;
typedef struct rasm_tile            { uint64_t id; } rasm_tile;

typedef uint32_t                    rasm_tile_refine;
enum
{
    RASM_TILE_REFINE_REPLACE        = 0,        /* the children stand in for it */
    RASM_TILE_REFINE_ADD            = 1,        /* the children add to it: it stays drawn with them */
};

typedef uint32_t                    rasm_tile_state;
enum
{
    RASM_TILE_STATE_EMPTY           = 0,
    RASM_TILE_STATE_REQUESTED       = 1,        /* handed out: give it its content */
    RASM_TILE_STATE_LOADING         = 2,
    RASM_TILE_STATE_READY           = 3,
    RASM_TILE_STATE_FAILED          = 4,
};

typedef struct rasm_tile_streamer_config
{
    uint32_t                        size;
    uint64_t                        memory_budget;                             /* bytes; 0: device_share of what the device's budget leaves */
    float                           device_share;
    uint32_t                        max_tiles;
    uint32_t                        max_loads_per_frame;
    uint32_t                        max_loads_in_flight;
    uint32_t                        max_drops_per_frame;
    uint32_t                        retry_failed_after;                        /* updates; 0: never */
} rasm_tile_streamer_config;

typedef struct rasm_tile_desc
{
    uint32_t                        size;
    rasm_tile                       parent;                                    /* 0: a root */
    rasm_dvec3                      center;                                    /* the bounding sphere, in world space */
    double                          radius;
    double                          geometric_error;                           /* world units; a leaf's is 0 */
    rasm_tile_refine                refine;
    uint64_t                        estimated_bytes;                           /* 0: the mean of the tiles measured so far */
} rasm_tile_desc;

/* What a tile owns from rasm_tile_streamer_set_tile_content on: the streamer adds the entities to each scene that
 * draws the tile, and destroys everything listed when it drops the tile, or at once when the tile does not take it
 * (RASM_ERROR_FAILED). An argument error (a NULL streamer, a size too small, a NULL array with a count) takes nothing:
 * the content stays the caller's. */
typedef struct rasm_tile_content
{
    uint32_t                        size;
    const rasm_entity*              entities;
    uint32_t                        entity_count;
    const rasm_mesh*                meshes;
    uint32_t                        mesh_count;
    const rasm_material*            materials;
    uint32_t                        material_count;
    const rasm_texture*             textures;
    uint32_t                        texture_count;
} rasm_tile_content;

typedef struct rasm_tile_streamer_stats
{
    uint32_t                        size;
    uint32_t                        tiles;
    uint32_t                        wanted;
    uint32_t                        ready;
    uint32_t                        loading;
    uint32_t                        failed;
    uint32_t                        drawn;
    uint32_t                        fallbacks;
    uint32_t                        holes;
    uint32_t                        waiting_for_budget;
    uint32_t                        loads_started;
    uint32_t                        dropped;
    uint64_t                        bytes;
    uint64_t                        peak_bytes;
    uint64_t                        budget;
    uint64_t                        device_budget;
    uint64_t                        device_usage;
    uint64_t                        total_loads;
    uint64_t                        total_drops;
} rasm_tile_streamer_stats;

/* a terrain tile, a square of its own frame (x and z across, y up) lifted by its heights. */
typedef struct rasm_terrain_tile_desc
{
    uint32_t                        size;
    rasm_dvec3                      center;                                    /* world space: the square's middle, at height 0 of its frame */
    rasm_quat                       orientation;                               /* the frame's axes in world space */
    double                          tile_size;                                 /* metres across */
    rasm_terrain_material           terrain;
    rasm_texture                    imagery;                                   /* the base color; 0: white */
    rasm_texture_transform          imagery_rect;                              /* where the tile is in the imagery */
    float                           roughness;
} rasm_terrain_tile_desc;

/* a tile's height samples on the CPU, width x width, row by row, the same as its heights texture. */
typedef struct rasm_terrain_heights
{
    const uint16_t*                 unorm16;                                   /* R16_UNORM samples, or */
    const float*                    floats;                                    /* R32_SFLOAT samples */
    uint32_t                        width;                                     /* cells + 3 */
} rasm_terrain_heights;

/* a mesh's data built on any thread (MeshBuild in C++), which rasm_create_mesh_from_build uploads. */
typedef struct rasm_mesh_build      rasm_mesh_build;

typedef struct rasm_mesh_build_options
{
    uint32_t                        size;
    rasm_bool                       lods;                                      /* simplified LODs; RASM_TRUE by default */
    rasm_bool                       meshlets;                                  /* meshlets for a sub-mesh of 1024 triangles or more; RASM_TRUE by default */
} rasm_mesh_build_options;

/* vector features (rasm/vector.h): geometry the add functions append to, on any thread. */
typedef struct rasm_vector_geometry rasm_vector_geometry;

typedef uint32_t                    rasm_line_join;
enum
{
    RASM_LINE_JOIN_MITER            = 0,
    RASM_LINE_JOIN_BEVEL            = 1,
    RASM_LINE_JOIN_ROUND            = 2,
};

typedef uint32_t                    rasm_line_cap;
enum
{
    RASM_LINE_CAP_BUTT              = 0,
    RASM_LINE_CAP_SQUARE            = 1,
    RASM_LINE_CAP_ROUND             = 2,
};

#define RASM_MAX_VECTOR_MITER       2.0f        /* half widths */

typedef struct rasm_line_shape
{
    uint32_t                        size;
    rasm_line_join                  join;                                      /* ROUND by default */
    rasm_line_cap                   cap;
    float                           miter_limit;                               /* half widths, 1 to RASM_MAX_VECTOR_MITER */
    float                           drape_width;                               /* metres, a draped line's whole width built into its mesh; 0 by default */
} rasm_line_shape;

typedef struct rasm_vector_placement
{
    uint32_t                        size;
    rasm_vec3                       up;                                        /* the ground's up, world space; (0, 1, 0) by default */
    const rasm_terrain_tile_desc*   drape_tile;                                /* NULL: at the points' own heights; else draped on this tile */
    rasm_terrain_heights            drape_heights;
} rasm_vector_placement;

/* text and labels (rasm/text.h). A font atlas is a signed distance field of a font's glyphs with their metrics,
 * built on any thread (FontAtlas in C++). */
typedef struct rasm_font_atlas      rasm_font_atlas;

#define RASM_MAX_FONTS              64          /* fonts alive at once */
#define RASM_MAX_LABELS             65536       /* labels of every entity alive at once */
#define RASM_MAX_LABEL_REACH        12.0f       /* ems a label's text may reach from its anchor */

typedef struct rasm_font_load_options
{
    uint32_t                        size;
    float                           em_size;                                   /* atlas pixels per em; 32 by default */
    float                           distance_range;                            /* atlas pixels the stored distance spans; 16 by default */
    const uint32_t*                 codepoints;                                /* NULL: ASCII and Latin-1 */
    uint32_t                        codepoint_count;
} rasm_font_load_options;

typedef uint32_t                    rasm_label_anchor;
enum
{
    RASM_LABEL_ANCHOR_CENTER        = 0,        /* the text's middle on the anchor */
    RASM_LABEL_ANCHOR_BOTTOM        = 1,        /* the text above the anchor */
    RASM_LABEL_ANCHOR_TOP           = 2,        /* the text below the anchor */
    RASM_LABEL_ANCHOR_LEFT          = 3,        /* the text right of the anchor */
    RASM_LABEL_ANCHOR_RIGHT         = 4,        /* the text left of the anchor */
};

typedef struct rasm_label_desc
{
    uint32_t                        size;
    rasm_dvec3                      position;                                  /* the anchor, world space */
    const char*                     text;                                      /* UTF-8; a line feed starts a new line */
    float                           priority;                                  /* collision keeps the higher first */
    rasm_label_anchor               anchor;
    rasm_vec2                       offset;                                    /* ems from the anchor, +y up */
    uint32_t                        feature_id;
} rasm_label_desc;

/* picking (rasm/picking.h). A pick asks a view what is under a rect of its pixels; its answer is ready a couple of
 * frames later. */
typedef struct rasm_pick            { uint64_t id; } rasm_pick;

#define RASM_MAX_PICK_SIZE          256         /* pixels on each side of a pick's rect */

enum
{
    RASM_PICK_SKIP_MESHES           = 1u << 0,  /* opaque and cut-out meshes, not terrain */
    RASM_PICK_SKIP_BLEND            = 1u << 1,  /* see-through meshes, not vector features */
    RASM_PICK_SKIP_TERRAIN          = 1u << 2,
    RASM_PICK_SKIP_VECTORS          = 1u << 3,  /* lines, polygons and points */
    RASM_PICK_SKIP_LABELS           = 1u << 4,
    RASM_PICK_SKIP_OVERLAYS         = 1u << 5,  /* overlay features, labels too */
    RASM_PICK_SKIP_POINTS           = 1u << 6,  /* point cloud chunks */
    RASM_PICK_SKIP_GLYPHS           = 1u << 7,  /* glyph chunks */
    RASM_PICK_SKIP_ALL              = (1u << 8) - 1,
};

enum
{
    RASM_PICK_HIT_FEATURE           = 1u << 0,  /* feature is set: a vector feature's id (a label's too), or a point's or glyph's index */
    RASM_PICK_HIT_LABEL             = 1u << 1,
    RASM_PICK_HIT_OVERLAY           = 1u << 2,
    RASM_PICK_HIT_TERRAIN           = 1u << 3,
    RASM_PICK_HIT_BACK_FACE         = 1u << 4,  /* the back of a double-sided surface; the normal faces the camera */
    RASM_PICK_HIT_POINT             = 1u << 5,  /* a point of a point cloud chunk: feature is its index */
    RASM_PICK_HIT_GLYPH             = 1u << 6,  /* a glyph of a glyph chunk: feature is its index */
};

typedef struct rasm_pick_desc
{
    uint32_t                        size;
    rasm_view_pixels                rect;                                      /* the view's pixels from its top-left corner; 1 x 1 at 0, 0 by default */
    float                           min_alpha;                                 /* a see-through surface is picked where its alpha is at least this; 0.5 by default */
    uint32_t                        skip;                                      /* RASM_PICK_SKIP_* */
} rasm_pick_desc;

typedef struct rasm_pick_hit
{
    uint32_t                        size;
    rasm_entity                     entity;                                    /* the entity the frame drew, which may be destroyed since */
    uint32_t                        sub_mesh;
    uint32_t                        feature;                                   /* a vector feature's id, or a point's or glyph's index (RASM_PICK_HIT_FEATURE), else 0 */
    uint32_t                        flags;                                     /* RASM_PICK_HIT_* */
    uint32_t                        pixels;                                    /* of the rect that show it */
    uint32_t                        x;                                         /* its pixel nearest the rect's centre */
    uint32_t                        y;
    rasm_dvec3                      position;                                  /* world space, at that pixel's centre */
    rasm_vec3                       normal;                                    /* world space */
    double                          distance;                                  /* from the camera */
} rasm_pick_hit;

/* offscreen export at any size (rasm/export.h). An export draws a still of a view in tiles over the frames of
 * rasm_render_views and writes it as it goes. */
typedef struct rasm_export          { uint64_t id; } rasm_export;

#define RASM_DEFAULT_EXPORT_TILE_SIZE 2048
#define RASM_MAX_EXPORT_SAMPLES     256

/* a PNG is sRGB with straight alpha, an EXR linear with premultiplied alpha. */
typedef uint32_t                    rasm_export_format;
enum
{
    RASM_EXPORT_FORMAT_PNG8         = 0,
    RASM_EXPORT_FORMAT_PNG16        = 1,
    RASM_EXPORT_FORMAT_EXR_HALF     = 2,
    RASM_EXPORT_FORMAT_EXR_FLOAT    = 3,
};

typedef uint32_t                    rasm_export_state;
enum
{
    RASM_EXPORT_STATE_RUNNING       = 0,
    RASM_EXPORT_STATE_DONE          = 1,
    RASM_EXPORT_STATE_FAILED        = 2,
};

typedef struct rasm_export_desc
{
    uint32_t                        size;
    uint32_t                        width;
    uint32_t                        height;
    const char*                     path;                                      /* UTF-8, copied; NULL or "": kept in memory for rasm_take_export */
    rasm_export_format              format;                                    /* PNG8 by default */
    uint32_t                        samples;                                   /* jittered frames averaged per pixel, 1 to RASM_MAX_EXPORT_SAMPLES; 16 by default */
    float                           pixel_scale;                               /* output pixels per pixel of sizes in pixels and of the LOD error; 1 by default */
    rasm_bool                       tone_map;                                  /* false: linear HDR, EXR only; true by default */
    rasm_bool                       transparent;                               /* no sky: alpha is what covers each pixel */
    rasm_bool                       msaa;                                      /* the view's MSAA in each sample too */
    uint32_t                        tile_size;                                 /* 0: RASM_DEFAULT_EXPORT_TILE_SIZE */
} rasm_export_desc;

typedef struct rasm_export_progress
{
    uint32_t                        size;
    rasm_export_state               state;
    uint32_t                        tiles_done;
    uint32_t                        tile_count;
    float                           fraction;                                  /* of its frames, 0 to 1 */
} rasm_export_progress;

/* what a mouse button's drag does (rasm/cameraInput.h), and a camera's reference grid (rasm/grid.h). */
typedef uint32_t                    rasm_camera_drag;
enum
{
    RASM_CAMERA_DRAG_NONE           = 0,
    RASM_CAMERA_DRAG_ORBIT          = 1,
    RASM_CAMERA_DRAG_PAN            = 2,
};

#define RASM_CAMERA_WHEEL_ZOOM      0.9f        /* a wheel step's scale of a trackball's radius or an orthographic box */
#define RASM_MIN_TRACK_BALL_RADIUS  1e-4f

typedef struct rasm_camera_buttons
{
    uint32_t                        size;
    rasm_camera_drag                left;                                      /* PAN by default */
    rasm_camera_drag                right;                                     /* ORBIT */
    rasm_camera_drag                middle;                                    /* PAN */
    rasm_camera_drag                back;                                      /* NONE */
    rasm_camera_drag                forward;                                   /* NONE */
    rasm_camera_drag                shift_left;                                /* ORBIT: the left button with shift held */
} rasm_camera_buttons;

typedef struct rasm_grid
{
    uint32_t                        size;
    rasm_bool                       enabled;
    rasm_dvec3                      origin;                                    /* world space */
    rasm_quat                       orientation;                               /* the plane is its local XZ plane */
    double                          cell_size;                                 /* the finest level's cells; 1 by default */
    uint32_t                        subdivisions;                              /* 2 to 1000; 10 by default */
    rasm_vec2                       extent;                                    /* half sizes along X and Z; 0: endless */
    rasm_vec4                       minor_color;                               /* linear, with alpha */
    rasm_vec4                       major_color;
    float                           line_width;                                /* pixels */
    float                           major_line_width;
    rasm_bool                       axes;
    rasm_vec4                       x_axis_color;
    rasm_vec4                       z_axis_color;
    float                           fade_distance;                             /* perspective; 0: no fade */
} rasm_grid;

/* a chunk of glyphs, up to RASM_MAX_GLYPH_CHUNK_GLYPHS: the first sub-mesh of shape (and its LODs) drawn once per
 * glyph, moved to its position (an offset from the entity's origin), turned by its orientation (a unit quaternion;
 * NULL: none) and stretched by its scale along the shape's axes (above 0, kept as half floats; NULL: 1). colors (RGBA8,
 * sRGB-encoded) or scalars may be given, not both. */
#define RASM_MAX_GLYPH_CHUNK_GLYPHS 65536u

typedef struct rasm_glyph_chunk_desc
{
    uint32_t                        size;
    rasm_mesh                       shape;
    const rasm_vec3*                positions;
    const rasm_quat*                orientations;
    const rasm_vec3*                scales;
    const uint32_t*                 colors;
    const float*                    scalars;
    uint32_t                        count;
} rasm_glyph_chunk_desc;

typedef uint32_t                    rasm_glyph_shape;
enum
{
    RASM_GLYPH_SHAPE_ARROW          = 0,        /* from the origin to +Y 1 */
    RASM_GLYPH_SHAPE_SPHERE         = 1,        /* diameter 1 */
    RASM_GLYPH_SHAPE_CUBE           = 2,        /* side 1 */
};

/* a chunk of a point cloud, up to RASM_MAX_POINT_CHUNK_POINTS points; positions are offsets from the entity's
 * origin, colors (RGBA8, sRGB-encoded) and scalars may be NULL. */
typedef struct rasm_point_cloud_chunk_desc
{
    uint32_t                        size;
    const rasm_vec3*                positions;
    const uint32_t*                 colors;
    const float*                    scalars;
    uint32_t                        count;
    float                           spacing;                                   /* between neighbouring points, for an ADAPTIVE size; 0: measured */
    uint32_t                        scalar_count;                              /* scalars for each point, one point after another, 1 to RASM_MAX_POINT_SCALARS; 1 by default */
} rasm_point_cloud_chunk_desc;

/* a chunk entity's share of its points drawn (a fade), and over each octant of its entity's space (x >= 0: 1,
 * y >= 0: 2, z >= 0: 4) the drawn share of a finer chunk there, which takes an ADAPTIVE size back to the material's. */
typedef struct rasm_point_chunk_lod
{
    uint32_t                        size;
    float                           drawn;                                     /* 1 by default */
    float                           finer[8];                                  /* 0 by default */
} rasm_point_chunk_lod;

/* Potree's octree of a point cloud in doubles (rasm_build_point_cloud_octree), its nodes chunks for a tile streamer. */
#define RASM_POINT_NODE_NONE        0xFFFFFFFFu

typedef struct rasm_point_cloud_octree rasm_point_cloud_octree;

typedef struct rasm_point_cloud_octree_desc
{
    uint32_t                        size;
    const rasm_dvec3*               positions;
    const uint32_t*                 colors;                                    /* as a chunk's; NULL: none */
    const float*                    scalars;                                   /* NULL: none */
    uint32_t                        count;
    uint32_t                        cells;                                     /* a node keeps a point of each cell of a cells^3 grid over its cube; 128 by default, a power of two */
    uint32_t                        max_node_points;                           /* a node with no more points left is a leaf with them all; 16384 by default */
} rasm_point_cloud_octree_desc;

typedef struct rasm_point_cloud_node
{
    uint32_t                        size;
    rasm_dvec3                      center;                                    /* its cube's centre: its points are offsets from it */
    double                          half_size;
    rasm_dvec3                      bounds_center;                             /* a sphere around its points and its children's: a tile's */
    double                          bounds_radius;
    float                           spacing;
    float                           geometric_error;                           /* its spacing, 0 for a leaf */
    uint32_t                        parent;                                    /* RASM_POINT_NODE_NONE: the root */
    uint32_t                        children[8];                               /* by octant; RASM_POINT_NODE_NONE: none */
    uint32_t                        first_point;
    uint32_t                        point_count;
    uint32_t                        level;
} rasm_point_cloud_node;

/* a LAS or LAZ file's points (rasm_asset_loader_load_point_cloud), with the rasm_c library only. */
typedef struct rasm_point_cloud     rasm_point_cloud;

typedef uint32_t                    rasm_point_cloud_scalar;
enum
{
    RASM_POINT_CLOUD_SCALAR_NONE            = 0,
    RASM_POINT_CLOUD_SCALAR_INTENSITY       = 1,
    RASM_POINT_CLOUD_SCALAR_CLASSIFICATION  = 2,
    RASM_POINT_CLOUD_SCALAR_ELEVATION       = 3,
    RASM_POINT_CLOUD_SCALAR_GPS_TIME        = 4,
    RASM_POINT_CLOUD_SCALAR_RETURN_NUMBER   = 5,
};

typedef struct rasm_point_cloud_load_options
{
    uint32_t                        size;
    rasm_point_cloud_scalar         scalar;                                    /* INTENSITY by default */
    rasm_bool                       z_up_to_y_up;                              /* (x, y, z) to (x, z, -y) */
} rasm_point_cloud_load_options;

/* What a loaded cloud holds; the pointers stay valid until rasm_point_cloud_destroy. */
typedef struct rasm_point_cloud_info
{
    uint32_t                        size;
    const rasm_dvec3*               positions;                                 /* as stored: ECEF, or a projection's metres */
    const uint32_t*                 colors;                                    /* RGBA8 sRGB; NULL for a point format without color */
    const float*                    scalars;                                   /* NULL for SCALAR_NONE */
    uint32_t                        count;
    rasm_dvec3                      bounds_min;
    rasm_dvec3                      bounds_max;
    const char*                     coordinate_system;                         /* OGC WKT, "" without */
    uint32_t                        point_format;
    uint32_t                        version_minor;
    rasm_bool                       compressed;                                /* LAZ */
} rasm_point_cloud_info;

/* the render graph (rasm/render/renderGraph.h). A graph is a list of passes, RASM's own and the application's;
 * rasm_render_graph_execute runs one frame of it. Each pass of the application names the resources it reads and writes
 * (the graph orders the passes and places the barriers from them) and a C function the graph calls while it records
 * the frame, which records the pass's commands through a rasm_commands. */
typedef struct rasm_render_graph    rasm_render_graph;
typedef struct rasm_commands        rasm_commands;                             /* valid only during the pass callback it was given to */
typedef struct rasm_buffer          { uint64_t id; } rasm_buffer;
typedef struct rasm_pipeline        { uint64_t id; } rasm_pipeline;            /* lives as long as its renderer; the same desc gives the same pipeline */
typedef struct rasm_shadow          { uint64_t id; } rasm_shadow;              /* a light's shadow maps in one graph, valid with that graph only */

#define RASM_PUSH_CONSTANTS_SIZE    16                                          /* bytes every pipeline's shaders see as push constants */
#define RASM_SCENE_COLOR_FORMAT     RASM_FORMAT_R16G16B16A16_SFLOAT             /* the scene passes' HDR color */
#define RASM_MOTION_FORMAT          RASM_FORMAT_R16G16_SFLOAT                   /* a scene target's second color, for TAA */
#define RASM_INVALID_INDEX          0xFFFFFFFFu                                 /* no bindless slot, no GPU timer */

typedef uint32_t                    rasm_pass_type;
enum
{
    RASM_PASS_TYPE_GRAPHICS         = 0,        /* draws into the render target or the window it writes */
    RASM_PASS_TYPE_COMPUTE          = 1,        /* dispatches; writes buffers, textures and storage render targets */
    RASM_PASS_TYPE_ASYNC_COMPUTE    = 2,        /* a compute pass on the compute queue, beside the graphics work; no render target */
};

typedef uint32_t                    rasm_pass_access;
enum
{
    RASM_PASS_ACCESS_READ_TEXTURE                   = 0,
    RASM_PASS_ACCESS_READ_BUFFER                    = 1,
    RASM_PASS_ACCESS_READ_RENDER_TARGET             = 2,    /* its colors, sampled */
    RASM_PASS_ACCESS_READ_PREVIOUS_RENDER_TARGET    = 3,    /* the colors a history target had the frame before */
    RASM_PASS_ACCESS_READ_PREVIOUS_BUFFER           = 4,    /* what the frame before wrote: adds no order in this frame */
    RASM_PASS_ACCESS_READ_DEPTH                     = 5,    /* its depth, sampled */
    RASM_PASS_ACCESS_WRITE_TEXTURE                  = 6,
    RASM_PASS_ACCESS_WRITE_BUFFER                   = 7,
    RASM_PASS_ACCESS_WRITE_RENDER_TARGET            = 8,    /* face: of a cube target; one written target per pass */
    RASM_PASS_ACCESS_WRITE_SWAPCHAIN                = 9,    /* id: a window, 0 the main one; the pass is skipped in a frame the window has no image */
};

/* One resource of a pass: id is the handle's id (a rasm_texture, rasm_buffer, rasm_render_target or rasm_window). */
typedef struct rasm_pass_resource
{
    rasm_pass_access                access;
    uint32_t                        face;
    uint64_t                        id;
} rasm_pass_resource;

/* Called during rasm_render_graph_execute, on its thread, once each frame the pass runs. It records the pass's commands
 * with the rasm_cmd_ functions and may call the queries (rasm_get_bindless_texture_index, rasm_get_render_target_color,
 * ...), but no function that starts a frame, changes a graph or destroys the renderer: those fail while a graph
 * records. It must return normally: no C++ exception, longjmp or Rust panic may leave it. */
typedef void (RASM_CALL* rasm_pass_callback)(void* user_data, rasm_commands* commands);

typedef struct rasm_pass_desc
{
    uint32_t                        size;
    const char*                     name;                                      /* copied; also its GPU timer's name */
    rasm_pass_type                  type;
    const rasm_pass_resource*       resources;                                 /* read during the call */
    uint32_t                        resource_count;
    rasm_pass_callback              execute;                                   /* NULL: a pass that records nothing (a graphics pass still clears what it writes) */
    void*                           user_data;                                 /* given to execute; must stay valid as long as the graph */
} rasm_pass_desc;

/* What a pass callback draws into: the size of its render target or window, in pixels. */
typedef struct rasm_pass_info
{
    uint32_t                        size;
    rasm_pass_type                  type;
    uint32_t                        width;                                     /* 0 for a compute pass that writes no render target */
    uint32_t                        height;
} rasm_pass_info;

/* rasm_render_graph_add_shadow_passes's maps (ShadowDesc in C++). */
typedef struct rasm_shadow_desc
{
    uint32_t                        size;
    rasm_light                      light;                                     /* a directional, spot or point light of the scene */
    uint32_t                        cascade_count;                             /* directional lights, 1 to 4; 4 by default */
    uint32_t                        map_size;                                  /* pixels; 2048 by default */
    float                           distance;                                  /* from the camera (directional) or the light; 50 by default */
    float                           split_lambda;                              /* directional lights; 0.7 by default */
    float                           light_size;                                /* above 0: softer away from what casts it, as under a light this large: a directional light's angle in radians (the sun: 0.0093), the others' diameter; 0 by default: the same narrow edge everywhere (2.7) */
} rasm_shadow_desc;

/* Where the tone-map pass draws (ViewOutput in C++). */
typedef struct rasm_view_output
{
    uint32_t                        size;
    rasm_view_rect                  rect;                                      /* all of it by default */
    rasm_render_target              target;                                    /* set: into this target, one color and no depth */
    rasm_window                     window;                                    /* without a target: this window; 0 the main one */
} rasm_view_output;

typedef uint32_t                    rasm_buffer_usage;
enum
{
    RASM_BUFFER_USAGE_INDEX          = 0,
    RASM_BUFFER_USAGE_INDIRECT       = 1,       /* draw and dispatch arguments */
    RASM_BUFFER_USAGE_UNIFORM        = 2,
    RASM_BUFFER_USAGE_STORAGE        = 3,
    RASM_BUFFER_USAGE_GPU_REFERENCE  = 4,       /* read and written through its GPU reference only */
    RASM_BUFFER_USAGE_TRANSFER       = 5,       /* only a copy source or destination: no GPU reference */
};

/* Every buffer but a TRANSFER one has a GPU reference (rasm_get_gpu_reference), 64 bits that a shader gets in its push
 * constants and reads as a GpuPtr: the buffer's address on Vulkan and Metal, another number on D3D12 and WebGPU. */
typedef struct rasm_buffer_desc
{
    uint32_t                        size;
    const char*                     name;
    rasm_buffer_usage               usage;                                     /* STORAGE by default */
    uint64_t                        byte_size;
    rasm_bool                       host_visible;                              /* mapped: rasm_write_buffer writes it at once */
    rasm_bool                       host_readable;                             /* host-visible, in cached memory, for rasm_read_buffer */
    rasm_bool                       staged;                                    /* filled once and big: never mapped on a discrete GPU */
    rasm_bool                       gpu_atomics;                               /* shaders' atomics write it: on WebGPU only atomics reach its words */
} rasm_buffer_desc;

typedef uint32_t                    rasm_pipeline_type;
enum
{
    RASM_PIPELINE_TYPE_GRAPHICS     = 0,
    RASM_PIPELINE_TYPE_COMPUTE      = 1,
};

typedef uint32_t                    rasm_blend_mode;
enum
{
    RASM_BLEND_MODE_NONE                = 0,
    RASM_BLEND_MODE_PREMULTIPLIED_ALPHA = 1,
    RASM_BLEND_MODE_ADDITIVE            = 2,
    RASM_BLEND_MODE_WEIGHTED            = 3,
    RASM_BLEND_MODE_WEIGHTED_MOTION     = 4,
    RASM_BLEND_MODE_ADDITIVE_COLOR      = 5,
};

typedef uint32_t                    rasm_primitive_topology;
enum
{
    RASM_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST  = 0,
    RASM_PRIMITIVE_TOPOLOGY_LINE_LIST      = 1,
    RASM_PRIMITIVE_TOPOLOGY_POINT_LIST     = 2,
    RASM_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP = 3,
    RASM_PRIMITIVE_TOPOLOGY_LINE_STRIP     = 4,
};

typedef uint32_t                    rasm_cull_mode;
enum
{
    RASM_CULL_MODE_NONE             = 0,
    RASM_CULL_MODE_FRONT            = 1,
    RASM_CULL_MODE_BACK             = 2,
};

typedef uint32_t                    rasm_sampler_type;
enum
{
    RASM_SAMPLER_TYPE_LINEAR_REPEAT           = 0,
    RASM_SAMPLER_TYPE_LINEAR_MIRRORED_REPEAT  = 1,
    RASM_SAMPLER_TYPE_LINEAR_CLAMP            = 2,
    RASM_SAMPLER_TYPE_NEAREST_REPEAT          = 3,
    RASM_SAMPLER_TYPE_NEAREST_MIRRORED_REPEAT = 4,
    RASM_SAMPLER_TYPE_NEAREST_CLAMP           = 5,
    RASM_SAMPLER_TYPE_LINEAR_REPEAT_MIRROR    = 6,   /* from here on u's mode, then v's */
    RASM_SAMPLER_TYPE_LINEAR_REPEAT_CLAMP     = 7,
    RASM_SAMPLER_TYPE_LINEAR_MIRROR_REPEAT    = 8,
    RASM_SAMPLER_TYPE_LINEAR_MIRROR_CLAMP     = 9,
    RASM_SAMPLER_TYPE_LINEAR_CLAMP_REPEAT     = 10,
    RASM_SAMPLER_TYPE_LINEAR_CLAMP_MIRROR     = 11,
    RASM_SAMPLER_TYPE_NEAREST_REPEAT_MIRROR   = 12,
    RASM_SAMPLER_TYPE_NEAREST_REPEAT_CLAMP    = 13,
    RASM_SAMPLER_TYPE_NEAREST_MIRROR_REPEAT   = 14,
    RASM_SAMPLER_TYPE_NEAREST_MIRROR_CLAMP    = 15,
    RASM_SAMPLER_TYPE_NEAREST_CLAMP_REPEAT    = 16,
    RASM_SAMPLER_TYPE_NEAREST_CLAMP_MIRROR    = 17,
};

/* Flags of rasm_cmd_memory_barrier. */
typedef uint32_t                    rasm_pipeline_stage;
#define RASM_PIPELINE_STAGE_COMPUTE     1u
#define RASM_PIPELINE_STAGE_GRAPHICS    2u
#define RASM_PIPELINE_STAGE_HOST        4u

/* A shader stage: an entry point of the desc's Slang source, or of its own SPIR-V when the desc has no source. SPIR-V is
 * for RASM_BACKEND_VULKAN alone: on another backend (rasm_get_backend) rasm_create_pipeline refuses a desc without source. */
typedef struct rasm_shader_stage
{
    const char*                     entry_point;                               /* NULL: vertMain, fragMain or compMain in source; main in SPIR-V */
    const void*                     spirv;
    uint64_t                        spirv_size;                                /* bytes, a multiple of 4 */
} rasm_shader_stage;

/* A pipeline sees RASM's bindless set (set 0: binding 0 the sampled textures, binding 1 the storage images) and
 * RASM_PUSH_CONSTANTS_SIZE bytes of push constants, and has no vertex input: shaders read their data through GPU
 * references. Depth is reversed-Z (near 1, far 0; the test passes greater or equal). */
typedef struct rasm_pipeline_desc
{
    uint32_t                        size;
    const char*                     name;
    rasm_pipeline_type              type;
    const char*                     source;                                    /* Slang, NUL-terminated; NULL: each stage's spirv (Vulkan only) */
    rasm_shader_stage               vertex;
    rasm_shader_stage               fragment;
    rasm_shader_stage               compute;
    rasm_render_target              target;                                    /* graphics: draws into targets with its formats and samples */
    rasm_window                     window;                                    /* graphics without a target: this window's format, no depth; 0 the main one */
    rasm_blend_mode                 blend_mode;                                /* NONE by default */
    rasm_bool                       depth_test;                                /* true by default */
    rasm_bool                       depth_write;                               /* true by default */
    rasm_primitive_topology         topology;                                  /* TRIANGLE_LIST by default */
} rasm_pipeline_desc;

/* debug views and the buffer inspector. */
#define RASM_MAX_VIEW_SHADOWS       4                                           /* rasm_view's shadows */
#define RASM_INSPECT_ALL_SAMPLES    0xFFFFFFFFu                                 /* rasm_inspection's sample: the samples' average */
#define RASM_INSPECT_TILES          24                                          /* rasm_inspection's level of LIGHT_CLUSTERS: the screen tiles' counts */

typedef uint32_t                    rasm_debug_view;
enum
{
    RASM_DEBUG_VIEW_NONE            = 0,
    RASM_DEBUG_VIEW_NORMALS         = 1,
    RASM_DEBUG_VIEW_UVS             = 2,
    RASM_DEBUG_VIEW_OVERDRAW        = 3,
    RASM_DEBUG_VIEW_LODS            = 4,
    RASM_DEBUG_VIEW_CULLING         = 5,
    RASM_DEBUG_VIEW_LIGHT_COUNT     = 6,
    RASM_DEBUG_VIEW_MESHLETS        = 7,
};

typedef uint32_t                    rasm_inspect_kind;
enum
{
    RASM_INSPECT_KIND_COLOR         = 0,                                       /* a color of a render target */
    RASM_INSPECT_KIND_DEPTH         = 1,                                       /* a render target's depth, as view depth */
    RASM_INSPECT_KIND_HIZ           = 2,                                       /* a scene view's Hi-Z level */
    RASM_INSPECT_KIND_LIGHT_CLUSTERS = 3,                                      /* a scene view's lights per cluster or screen tile */
};

/* What the RASM window's Buffers section shows (Inspection in C++); it needs the UI (rasm_renderer_config's ui). */
typedef struct rasm_inspection
{
    uint32_t                        size;
    const char*                     target;                                    /* a render target's name, for HIZ and LIGHT_CLUSTERS the view's; NULL or "": nothing. Copied by rasm_set_inspection */
    rasm_inspect_kind               kind;                                      /* COLOR by default */
    uint32_t                        attachment;                                /* COLOR: which color */
    uint32_t                        face;                                      /* a cube target's face; HIZ, LIGHT_CLUSTERS: the view's face */
    uint32_t                        level;                                     /* HIZ: the level; LIGHT_CLUSTERS: the depth slice, or RASM_INSPECT_TILES */
    uint32_t                        sample;                                    /* a multisampled target's sample, or RASM_INSPECT_ALL_SAMPLES */
    uint32_t                        channel;                                   /* COLOR: 0 all, 1 to 4 red, green, blue or alpha alone as gray */
    float                           exposure;                                  /* COLOR: the multiplier before the clamp to 0..1; 1 by default */
    float                           depth_range;                               /* DEPTH, HIZ: the view depth shown black; 50 by default */
    rasm_entity                     entity;                                    /* the GPU tables' rows of this entity; 0: none */
} rasm_inspection;

/* Called each frame between Dear ImGui's NewFrame and Render, on the thread that renders, during rasm_render,
 * rasm_render_views or rasm_render_graph_execute, before the scene goes to the GPU: its scene changes show in that
 * frame. It draws with a binding's own Dear ImGui that shares RASM's context (rasm_get_imgui_context) and may call the
 * queries and scene changes, but no function that starts a frame, changes a graph or destroys what the frame uses:
 * those fail while the renderer records. It must return normally. */
typedef void (RASM_CALL* rasm_ui_callback)(void* user_data);

/* Dear ImGui's ImGuiMemAllocFunc and ImGuiMemFreeFunc. */
typedef void* (*rasm_imgui_alloc_func)(size_t size, void* user_data);
typedef void (*rasm_imgui_free_func)(void* pointer, void* user_data);

typedef void (RASM_CALL* rasm_log_callback)(void* user_data, rasm_log_level level, const char* message);

/* The library */
RASM_C_API uint32_t         RASM_CALL rasm_get_version(void);
RASM_C_API const char*      RASM_CALL rasm_get_last_error(void);
RASM_C_API void             RASM_CALL rasm_clear_last_error(void);
RASM_C_API void             RASM_CALL rasm_set_log_callback(rasm_log_callback callback, void* user_data);
RASM_C_API uint32_t         RASM_CALL rasm_get_base_path(char* buffer, uint32_t capacity);

/* Defaults of the sized structs */
RASM_C_API rasm_result      RASM_CALL rasm_renderer_config_init(rasm_renderer_config* config, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_asset_loader_config_init(rasm_asset_loader_config* config, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_engine_config_init(rasm_engine_config* config, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_texture_desc_init(rasm_texture_desc* desc, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_light_desc_init(rasm_light_desc* desc, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_scene_environment_init(rasm_scene_environment* environment, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_camera_projection_init(rasm_camera_projection* projection, uint32_t size);

/* Renderer, Engine, AssetLoader */
RASM_C_API rasm_result      RASM_CALL rasm_renderer_create(uint32_t api_version, const rasm_renderer_config* config, rasm_renderer** renderer);
RASM_C_API void             RASM_CALL rasm_renderer_destroy(rasm_renderer* renderer);
RASM_C_API rasm_result      RASM_CALL rasm_engine_create(uint32_t api_version, const rasm_engine_config* config, rasm_engine** engine);
RASM_C_API void             RASM_CALL rasm_engine_destroy(rasm_engine* engine);
RASM_C_API rasm_renderer*   RASM_CALL rasm_engine_get_renderer(rasm_engine* engine);
RASM_C_API rasm_asset_loader* RASM_CALL rasm_engine_get_asset_loader(rasm_engine* engine);
RASM_C_API rasm_result      RASM_CALL rasm_asset_loader_create(rasm_renderer* renderer, const rasm_asset_loader_config* config, rasm_asset_loader** loader);
RASM_C_API void             RASM_CALL rasm_asset_loader_destroy(rasm_asset_loader* loader);

/* Frame */
RASM_C_API rasm_bool        RASM_CALL rasm_running(rasm_renderer* renderer);
RASM_C_API void             RASM_CALL rasm_render(rasm_renderer* renderer, rasm_scene scene, rasm_camera camera);
RASM_C_API void             RASM_CALL rasm_wait_for_loads(rasm_renderer* renderer);

/* Scenes */
RASM_C_API rasm_scene       RASM_CALL rasm_create_scene(rasm_renderer* renderer);
RASM_C_API rasm_result      RASM_CALL rasm_destroy_scene(rasm_renderer* renderer, rasm_scene scene);
RASM_C_API rasm_result      RASM_CALL rasm_add_entity_to_scene(rasm_renderer* renderer, rasm_scene scene, rasm_entity entity);
RASM_C_API rasm_result      RASM_CALL rasm_remove_entity_from_scene(rasm_renderer* renderer, rasm_scene scene, rasm_entity entity);
RASM_C_API rasm_result      RASM_CALL rasm_add_camera_to_scene(rasm_renderer* renderer, rasm_scene scene, rasm_camera camera);
RASM_C_API rasm_result      RASM_CALL rasm_add_light_to_scene(rasm_renderer* renderer, rasm_scene scene, rasm_light light);
RASM_C_API rasm_result      RASM_CALL rasm_remove_light_from_scene(rasm_renderer* renderer, rasm_scene scene, rasm_light light);
RASM_C_API rasm_result      RASM_CALL rasm_set_scene_environment(rasm_renderer* renderer, rasm_scene scene, const rasm_scene_environment* environment);

/* Entities */
RASM_C_API rasm_entity      RASM_CALL rasm_create_entity(rasm_renderer* renderer, const char* name, rasm_mesh mesh, rasm_material material, const rasm_transform* transform);
RASM_C_API rasm_result      RASM_CALL rasm_destroy_entity(rasm_renderer* renderer, rasm_entity entity);
RASM_C_API rasm_result      RASM_CALL rasm_get_transform(rasm_renderer* renderer, rasm_entity entity, rasm_transform* transform);
RASM_C_API rasm_result      RASM_CALL rasm_update_transform(rasm_renderer* renderer, rasm_entity entity, const rasm_transform* transform);

/* Meshes */
RASM_C_API rasm_mesh        RASM_CALL rasm_create_mesh(rasm_renderer* renderer, const rasm_vertex* vertices, uint32_t vertex_count, const uint32_t* indices, uint32_t index_count, const uint32_t* colors);
RASM_C_API rasm_result      RASM_CALL rasm_destroy_mesh(rasm_renderer* renderer, rasm_mesh mesh);
RASM_C_API rasm_bool        RASM_CALL rasm_is_mesh_loaded(rasm_renderer* renderer, rasm_mesh mesh);
RASM_C_API uint32_t         RASM_CALL rasm_pack_vertex_color(rasm_vec4 linear_color);

/* Materials and textures */
RASM_C_API rasm_material    RASM_CALL rasm_create_material(rasm_renderer* renderer, rasm_material_type type, const rasm_texture* textures, uint32_t texture_count, rasm_bool double_sided);
RASM_C_API rasm_result      RASM_CALL rasm_get_material(rasm_renderer* renderer, rasm_material material, rasm_material_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_update_material(rasm_renderer* renderer, rasm_material material, const rasm_material_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_destroy_material(rasm_renderer* renderer, rasm_material material);
RASM_C_API rasm_texture     RASM_CALL rasm_create_texture(rasm_renderer* renderer, const rasm_texture_desc* desc, const void* pixels);
RASM_C_API rasm_result      RASM_CALL rasm_destroy_texture(rasm_renderer* renderer, rasm_texture texture);
RASM_C_API rasm_bool        RASM_CALL rasm_is_texture_loaded(rasm_renderer* renderer, rasm_texture texture);

/* Lights */
RASM_C_API rasm_light       RASM_CALL rasm_create_light(rasm_renderer* renderer, const rasm_light_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_get_light(rasm_renderer* renderer, rasm_light light, rasm_light_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_update_light(rasm_renderer* renderer, rasm_light light, const rasm_light_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_destroy_light(rasm_renderer* renderer, rasm_light light);

/* Cameras */
RASM_C_API rasm_camera      RASM_CALL rasm_create_camera(rasm_renderer* renderer, const rasm_camera_projection* projection, const rasm_transform* transform);
RASM_C_API rasm_result      RASM_CALL rasm_destroy_camera(rasm_renderer* renderer, rasm_camera camera);
RASM_C_API rasm_result      RASM_CALL rasm_get_camera_transform(rasm_renderer* renderer, rasm_camera camera, rasm_transform* transform);
RASM_C_API rasm_result      RASM_CALL rasm_set_camera_transform(rasm_renderer* renderer, rasm_camera camera, const rasm_transform* transform);
RASM_C_API rasm_result      RASM_CALL rasm_get_camera_projection(rasm_renderer* renderer, rasm_camera camera, rasm_camera_projection* projection);
RASM_C_API rasm_result      RASM_CALL rasm_set_camera_projection(rasm_renderer* renderer, rasm_camera camera, const rasm_camera_projection* projection);
RASM_C_API float            RASM_CALL rasm_get_camera_exposure(rasm_renderer* renderer, rasm_camera camera);
RASM_C_API rasm_result      RASM_CALL rasm_set_camera_exposure(rasm_renderer* renderer, rasm_camera camera, float exposure);
RASM_C_API float            RASM_CALL rasm_get_camera_bloom_strength(rasm_renderer* renderer, rasm_camera camera);
RASM_C_API rasm_result      RASM_CALL rasm_set_camera_bloom_strength(rasm_renderer* renderer, rasm_camera camera, float strength);
RASM_C_API rasm_result      RASM_CALL rasm_reset_camera_history(rasm_renderer* renderer, rasm_camera camera);
RASM_C_API rasm_result      RASM_CALL rasm_get_view_matrix(rasm_renderer* renderer, rasm_camera camera, rasm_mat4* matrix);
RASM_C_API rasm_result      RASM_CALL rasm_get_projection_matrix(rasm_renderer* renderer, rasm_camera camera, float aspect, rasm_mat4* matrix);

/* Environments */
RASM_C_API rasm_result      RASM_CALL rasm_destroy_environment(rasm_renderer* renderer, rasm_environment environment);
RASM_C_API rasm_bool        RASM_CALL rasm_is_environment_loaded(rasm_renderer* renderer, rasm_environment environment);

/* Loading files (rasm_c only). load_mesh reads .obj, .gltf, .glb and rasm-cook's .rmesh. */
RASM_C_API rasm_mesh        RASM_CALL rasm_asset_loader_load_mesh(rasm_asset_loader* loader, const char* path);
RASM_C_API rasm_mesh        RASM_CALL rasm_asset_loader_load_gltf(rasm_asset_loader* loader, const char* path);
RASM_C_API rasm_texture     RASM_CALL rasm_asset_loader_load_texture(rasm_asset_loader* loader, const char* path, rasm_format format);
RASM_C_API rasm_environment RASM_CALL rasm_asset_loader_load_environment(rasm_asset_loader* loader, const char* path);
RASM_C_API void             RASM_CALL rasm_asset_loader_wait_for_loads(rasm_asset_loader* loader);
RASM_C_API uint32_t         RASM_CALL rasm_asset_loader_resolve_asset_path(rasm_asset_loader* loader, const char* path, char* buffer, uint32_t capacity);

/* Readback */
RASM_C_API rasm_readback    RASM_CALL rasm_read_frame(rasm_renderer* renderer, rasm_readback_format format);
RASM_C_API rasm_bool        RASM_CALL rasm_is_readback_ready(rasm_renderer* renderer, rasm_readback readback);
RASM_C_API rasm_result      RASM_CALL rasm_take_readback(rasm_renderer* renderer, rasm_readback readback, rasm_image* image);
RASM_C_API rasm_image*      RASM_CALL rasm_image_create(void);
RASM_C_API void             RASM_CALL rasm_image_destroy(rasm_image* image);
RASM_C_API rasm_image_data  RASM_CALL rasm_image_get(const rasm_image* image);
RASM_C_API rasm_result      RASM_CALL rasm_image_write_png(const rasm_image* image, const char* path);
RASM_C_API rasm_result      RASM_CALL rasm_image_read_png(rasm_image* image, const char* path);

/* Defaults of the sized structs */
RASM_C_API rasm_result      RASM_CALL rasm_window_desc_init(rasm_window_desc* desc, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_input_event_init(rasm_input_event* event, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_camera_input_init(rasm_camera_input* input, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_camera_controller_init(rasm_camera_controller* controller, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_view_init(rasm_view* view, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_render_target_desc_init(rasm_render_target_desc* desc, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_animation_play_init(rasm_animation_play* play, uint32_t size);

/* Windows */
RASM_C_API rasm_window      RASM_CALL rasm_get_main_window(rasm_renderer* renderer);
RASM_C_API rasm_window      RASM_CALL rasm_add_window(rasm_renderer* renderer, const rasm_window_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_remove_window(rasm_renderer* renderer, rasm_window window);
RASM_C_API rasm_result      RASM_CALL rasm_get_window(rasm_renderer* renderer, rasm_window window, rasm_window_info* info);
RASM_C_API rasm_result      RASM_CALL rasm_set_window_size(rasm_renderer* renderer, rasm_window window, uint32_t width, uint32_t height, uint32_t pixel_width, uint32_t pixel_height);
RASM_C_API rasm_result      RASM_CALL rasm_set_window_content_scale(rasm_renderer* renderer, rasm_window window, float scale);
RASM_C_API rasm_readback    RASM_CALL rasm_read_window_frame(rasm_renderer* renderer, rasm_window window, rasm_readback_format format);

/* Input */
RASM_C_API void             RASM_CALL rasm_poll_events(rasm_renderer* renderer);
RASM_C_API rasm_result      RASM_CALL rasm_add_input_event(rasm_renderer* renderer, const rasm_input_event* event);
RASM_C_API uint32_t         RASM_CALL rasm_get_input_event_count(rasm_renderer* renderer);
RASM_C_API rasm_result      RASM_CALL rasm_get_input_event(rasm_renderer* renderer, uint32_t index, rasm_input_event* event);
RASM_C_API rasm_result      RASM_CALL rasm_get_camera_input(rasm_renderer* renderer, rasm_camera_input* input);
RASM_C_API rasm_ui_input_capture RASM_CALL rasm_get_ui_input_capture(rasm_renderer* renderer);
RASM_C_API float            RASM_CALL rasm_get_delta_time(rasm_renderer* renderer);

/* Camera controllers and their input */
RASM_C_API rasm_result      RASM_CALL rasm_get_camera_controller(rasm_renderer* renderer, rasm_camera camera, rasm_camera_controller* controller);
RASM_C_API rasm_result      RASM_CALL rasm_set_camera_controller(rasm_renderer* renderer, rasm_camera camera, const rasm_camera_controller* controller);
RASM_C_API rasm_result      RASM_CALL rasm_update_camera(rasm_renderer* renderer, rasm_camera camera, const rasm_camera_input* input);
RASM_C_API rasm_camera_rig* RASM_CALL rasm_camera_rig_create(const rasm_camera_controller* controller, const rasm_transform* transform);
RASM_C_API void             RASM_CALL rasm_camera_rig_destroy(rasm_camera_rig* rig);
RASM_C_API rasm_result      RASM_CALL rasm_camera_rig_update(rasm_camera_rig* rig, const rasm_camera_input* input);
RASM_C_API rasm_result      RASM_CALL rasm_camera_rig_get_transform(const rasm_camera_rig* rig, rasm_transform* transform, rasm_transform* target_transform);
RASM_C_API rasm_camera_input_state* RASM_CALL rasm_camera_input_state_create(void);
RASM_C_API void             RASM_CALL rasm_camera_input_state_destroy(rasm_camera_input_state* state);
RASM_C_API rasm_result      RASM_CALL rasm_camera_input_state_add_event(rasm_camera_input_state* state, const rasm_input_event* event, const rasm_input_area* area, const rasm_ui_input_capture* capture);
RASM_C_API rasm_result      RASM_CALL rasm_camera_input_state_take(rasm_camera_input_state* state, const rasm_ui_input_capture* capture, float delta_time, rasm_camera_input* input);
RASM_C_API rasm_vec2        RASM_CALL rasm_to_input_ndc(float x, float y, const rasm_input_area* area);
RASM_C_API rasm_input_area  RASM_CALL rasm_get_input_area(rasm_renderer* renderer, rasm_window window, const rasm_view_rect* rect);

/* Views and render targets */
RASM_C_API rasm_result      RASM_CALL rasm_render_views(rasm_renderer* renderer, const rasm_view* views, uint32_t view_count);
RASM_C_API rasm_view_pixels RASM_CALL rasm_get_view_pixels(const rasm_view_rect* rect, uint32_t width, uint32_t height);
RASM_C_API rasm_render_target RASM_CALL rasm_create_render_target(rasm_renderer* renderer, const rasm_render_target_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_resize_render_target(rasm_renderer* renderer, rasm_render_target target, uint32_t width, uint32_t height);
RASM_C_API rasm_result      RASM_CALL rasm_destroy_render_target(rasm_renderer* renderer, rasm_render_target target);

/* Animation */
RASM_C_API void             RASM_CALL rasm_set_animation_time(rasm_renderer* renderer, double seconds);
RASM_C_API rasm_result      RASM_CALL rasm_play_animation(rasm_renderer* renderer, rasm_entity entity, const rasm_animation_play* play);
RASM_C_API rasm_result      RASM_CALL rasm_stop_animation(rasm_renderer* renderer, rasm_entity entity);
RASM_C_API uint32_t         RASM_CALL rasm_get_animation_count(rasm_renderer* renderer, rasm_mesh mesh);
RASM_C_API uint32_t         RASM_CALL rasm_get_animation_name(rasm_renderer* renderer, rasm_mesh mesh, uint32_t index, char* buffer, uint32_t capacity);
RASM_C_API float            RASM_CALL rasm_get_animation_duration(rasm_renderer* renderer, rasm_mesh mesh, uint32_t index);
RASM_C_API int32_t          RASM_CALL rasm_find_animation(rasm_renderer* renderer, rasm_mesh mesh, const char* name);
RASM_C_API rasm_result      RASM_CALL rasm_set_morph_weights(rasm_renderer* renderer, rasm_entity entity, const float* weights, uint32_t count);
RASM_C_API rasm_result      RASM_CALL rasm_clear_morph_weights(rasm_renderer* renderer, rasm_entity entity);
RASM_C_API uint32_t         RASM_CALL rasm_get_morph_target_count(rasm_renderer* renderer, rasm_mesh mesh);
RASM_C_API uint32_t         RASM_CALL rasm_get_morph_target_name(rasm_renderer* renderer, rasm_mesh mesh, uint32_t index, char* buffer, uint32_t capacity);

/* Stats */
RASM_C_API rasm_result      RASM_CALL rasm_get_frame_stats(rasm_renderer* renderer, rasm_frame_stats* stats);
RASM_C_API rasm_result      RASM_CALL rasm_get_pool_stats(rasm_renderer* renderer, rasm_pool_stats* stats);
RASM_C_API rasm_result      RASM_CALL rasm_get_load_stats(rasm_renderer* renderer, rasm_load_stats* stats);
RASM_C_API rasm_result      RASM_CALL rasm_asset_loader_get_load_stats(rasm_asset_loader* loader, rasm_load_stats* stats);

/* Positions in doubles. Each view draws in its camera's render space, the world minus the camera's
 * position; rasm_to_render_position and rasm_to_world_position convert between the two (picking, readbacks). */
RASM_C_API rasm_result      RASM_CALL rasm_camera_rig_set_free_fly_up(rasm_camera_rig* rig, rasm_vec3 up);
RASM_C_API rasm_vec3        RASM_CALL rasm_to_render_position(rasm_dvec3 world_position, rasm_dvec3 origin);
RASM_C_API rasm_dvec3       RASM_CALL rasm_to_world_position(rasm_vec3 render_position, rasm_dvec3 origin);

/* Tile streaming. The streamer keeps a scene's tiles in GPU memory under a byte budget: each frame set the
 * views, walk your tree with the screen error, pass the tiles to draw to update, and give each tile it hands out its
 * content. Destroy it before its renderer. The tiles to load stay valid until the next update. */
RASM_C_API rasm_result      RASM_CALL rasm_tile_streamer_config_init(rasm_tile_streamer_config* config, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_tile_desc_init(rasm_tile_desc* desc, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_tile_content_init(rasm_tile_content* content, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_tile_streamer_create(rasm_renderer* renderer, rasm_scene scene, const rasm_tile_streamer_config* config, rasm_tile_streamer** streamer);
RASM_C_API void             RASM_CALL rasm_tile_streamer_destroy(rasm_tile_streamer* streamer);
RASM_C_API rasm_tile        RASM_CALL rasm_tile_streamer_create_tile(rasm_tile_streamer* streamer, const rasm_tile_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_tile_streamer_destroy_tile(rasm_tile_streamer* streamer, rasm_tile tile);
RASM_C_API rasm_result      RASM_CALL rasm_tile_streamer_set_views(rasm_tile_streamer* streamer, const rasm_view* views, uint32_t view_count);
RASM_C_API double           RASM_CALL rasm_tile_streamer_get_screen_error(rasm_tile_streamer* streamer, rasm_dvec3 center, double radius, double geometric_error);
RASM_C_API double           RASM_CALL rasm_tile_streamer_get_tile_screen_error(rasm_tile_streamer* streamer, rasm_tile tile);
RASM_C_API rasm_result      RASM_CALL rasm_tile_streamer_update(rasm_tile_streamer* streamer, const rasm_tile* wanted, uint32_t wanted_count);
RASM_C_API const rasm_tile* RASM_CALL rasm_tile_streamer_get_tiles_to_load(rasm_tile_streamer* streamer, uint32_t* count);
RASM_C_API rasm_result      RASM_CALL rasm_tile_streamer_set_tile_content(rasm_tile_streamer* streamer, rasm_tile tile, const rasm_tile_content* content);
RASM_C_API rasm_tile_state  RASM_CALL rasm_tile_streamer_get_tile_state(rasm_tile_streamer* streamer, rasm_tile tile);
RASM_C_API rasm_bool        RASM_CALL rasm_tile_streamer_is_tile_drawn(rasm_tile_streamer* streamer, rasm_tile tile);
RASM_C_API rasm_result      RASM_CALL rasm_tile_streamer_get_stats(rasm_tile_streamer* streamer, rasm_tile_streamer_stats* stats);

/* Terrain from height map tiles. rasm_create_terrain_tile makes a TERRAIN material and an entity (not in a
 * scene) on the grid every tile of its cells shares (rasm_get_terrain_mesh, which a tile's content does not list). The
 * CPU helpers follow the rule the shader draws: to put objects and cameras on the ground, and to check a picked point. */
RASM_C_API rasm_result      RASM_CALL rasm_terrain_tile_desc_init(rasm_terrain_tile_desc* desc, uint32_t size);
RASM_C_API rasm_mesh        RASM_CALL rasm_get_terrain_mesh(rasm_renderer* renderer, uint32_t cells);
RASM_C_API rasm_result      RASM_CALL rasm_create_terrain_tile(rasm_renderer* renderer, const rasm_terrain_tile_desc* desc, rasm_entity* entity, rasm_material* material);
RASM_C_API rasm_result      RASM_CALL rasm_get_terrain_transform(const rasm_terrain_tile_desc* desc, rasm_transform* transform);
RASM_C_API double           RASM_CALL rasm_sample_terrain_height(const rasm_terrain_heights* heights, const rasm_terrain_material* terrain, double u, double v);
RASM_C_API rasm_result      RASM_CALL rasm_get_terrain_position(const rasm_terrain_tile_desc* desc, const rasm_terrain_heights* heights, double u, double v, rasm_dvec3* position);

/* Meshes built on any thread, and vector features. rasm_build_mesh checks and builds a mesh's data with no
 * renderer, so any thread may call it; rasm_create_mesh_from_build uploads it on the renderer's thread and destroys the
 * build, whatever it returns. The vector geometry functions append lines, polygons and points to a geometry, also on any
 * thread (one thread per geometry); rasm_build_vector_mesh builds its data with no LODs and no meshlets and empties it.
 * Draw the mesh with a RASM_MATERIAL_TYPE_VECTOR material, on an entity at the origin the features were given. */
RASM_C_API rasm_result      RASM_CALL rasm_mesh_build_options_init(rasm_mesh_build_options* options, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_build_mesh(const rasm_vertex* vertices, uint32_t vertex_count, const uint32_t* indices, uint32_t index_count, const uint32_t* colors, const rasm_mesh_build_options* options, rasm_mesh_build** build);
RASM_C_API void             RASM_CALL rasm_mesh_build_destroy(rasm_mesh_build* build);
RASM_C_API rasm_mesh        RASM_CALL rasm_create_mesh_from_build(rasm_renderer* renderer, rasm_mesh_build* build);
RASM_C_API rasm_result      RASM_CALL rasm_line_shape_init(rasm_line_shape* shape, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_vector_placement_init(rasm_vector_placement* placement, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_vector_geometry_create(rasm_vector_geometry** geometry);
RASM_C_API void             RASM_CALL rasm_vector_geometry_destroy(rasm_vector_geometry* geometry);
RASM_C_API rasm_result      RASM_CALL rasm_vector_geometry_get_size(const rasm_vector_geometry* geometry, uint32_t* vertex_count, uint32_t* index_count);
RASM_C_API rasm_result      RASM_CALL rasm_vector_add_lines(rasm_vector_geometry* geometry, rasm_dvec3 origin, const rasm_dvec3* points, const uint32_t* line_sizes, uint32_t line_count, const rasm_line_shape* shape, const rasm_vector_placement* placement, const uint32_t* feature_ids);
RASM_C_API rasm_result      RASM_CALL rasm_vector_add_polygons(rasm_vector_geometry* geometry, rasm_dvec3 origin, const rasm_dvec3* points, const uint32_t* ring_sizes, const uint32_t* ring_counts, uint32_t polygon_count, const rasm_vector_placement* placement, const uint32_t* feature_ids);
RASM_C_API rasm_result      RASM_CALL rasm_vector_add_points(rasm_vector_geometry* geometry, rasm_dvec3 origin, const rasm_dvec3* points, uint32_t point_count, const rasm_vector_placement* placement, const uint32_t* feature_ids, const rasm_vec4* icon_rects);
RASM_C_API rasm_result      RASM_CALL rasm_build_vector_mesh(rasm_vector_geometry* geometry, rasm_mesh_build** build);

/* Text and labels. rasm_build_font_atlas builds a TrueType or OpenType font's atlas on any thread, and
 * rasm_asset_loader_load_font reads the file first; rasm_create_font uploads an atlas, which the caller keeps for
 * laying labels out. rasm_vector_add_labels lays each label's text out with the atlas (kerning, lines centred, no
 * complex shaping) into the geometry, on any thread; labels is an array of sized structs, each the size of the first.
 * Each view and frame the renderer places the labels: the higher priority first, never overlapping, fading in and out.
 * Draw the mesh with a VECTOR material whose font is the atlas's rasm_create_font. */
RASM_C_API rasm_result      RASM_CALL rasm_font_load_options_init(rasm_font_load_options* options, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_label_desc_init(rasm_label_desc* desc, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_build_font_atlas(const void* data, uint64_t data_size, const rasm_font_load_options* options, rasm_font_atlas** atlas);
RASM_C_API rasm_result      RASM_CALL rasm_asset_loader_load_font(rasm_asset_loader* loader, const char* path, const rasm_font_load_options* options, rasm_font_atlas** atlas);
RASM_C_API void             RASM_CALL rasm_font_atlas_destroy(rasm_font_atlas* atlas);
RASM_C_API rasm_font        RASM_CALL rasm_create_font(rasm_renderer* renderer, const rasm_font_atlas* atlas);
RASM_C_API rasm_result      RASM_CALL rasm_destroy_font(rasm_renderer* renderer, rasm_font font);
RASM_C_API rasm_result      RASM_CALL rasm_vector_add_labels(rasm_vector_geometry* geometry, rasm_dvec3 origin, const rasm_font_atlas* atlas, const rasm_label_desc* labels, uint32_t label_count, const rasm_vector_placement* placement);

/* Picking. rasm_pick_view asks a view of rasm_render_views (rasm_pick_target: a scene view of the
 * application's own graph) what is under desc->rect of its pixels, as that frame drew it: the pixels' centres, no TAA
 * jitter, one sample per pixel. The next frame's end draws it, and rasm_is_pick_ready says when its answer is in,
 * without waiting. rasm_take_pick writes up to capacity hits, nearest the rect's centre first, into an array whose
 * elements have the size of the first (set hits[0].size, with rasm_pick_hit_init; the others get it); hit_count gets
 * how many there are. A hit names the entity the frame drew, which may be destroyed since: rasm_is_entity_alive tells.
 * rasm_get_view_pixel turns a point of a window (a mouse position) into a pixel of the window view at rect. */
RASM_C_API rasm_result      RASM_CALL rasm_pick_desc_init(rasm_pick_desc* desc, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_pick_hit_init(rasm_pick_hit* hit, uint32_t size);
RASM_C_API rasm_pick        RASM_CALL rasm_pick_view(rasm_renderer* renderer, const rasm_view* view, const rasm_pick_desc* desc);
RASM_C_API rasm_pick        RASM_CALL rasm_pick_target(rasm_renderer* renderer, rasm_scene scene, rasm_camera camera, rasm_render_target target, const rasm_pick_desc* desc);
RASM_C_API rasm_bool        RASM_CALL rasm_is_pick_ready(rasm_renderer* renderer, rasm_pick pick);
RASM_C_API rasm_result      RASM_CALL rasm_take_pick(rasm_renderer* renderer, rasm_pick pick, rasm_pick_hit* hits, uint32_t capacity, uint32_t* hit_count);
RASM_C_API rasm_bool        RASM_CALL rasm_is_entity_alive(rasm_renderer* renderer, rasm_entity entity);
RASM_C_API rasm_bool        RASM_CALL rasm_get_view_pixel(rasm_renderer* renderer, rasm_window window, const rasm_view_rect* rect, float x, float y, uint32_t* pixel_x, uint32_t* pixel_y);

/* Orthographic controls and reference grids. A camera input state's buttons decide which drag each mouse
 * button starts (rasm_camera_buttons_init: left and middle pan, right and shift + left orbit); rasm_set_camera_buttons sets
 * the renderer's own. A drag follows rasm_input_event's dx and dy (a move without them: its change of position), and
 * rasm_set_mouse_grab hides the pointer during a drag so it goes on past the window's edge (the renderer's own camera
 * input does it by itself). A trackball orbits as a turntable (track_ball_style, around track_ball_up, no roll) or an
 * arcball, from the drag's motion. A trackball pans its center with a pan drag, and its wheel scales the radius by
 * RASM_CAMERA_WHEEL_ZOOM a step, or, for an orthographic projection, the box at the pointer: rasm_update_camera passes the
 * camera's projection, rasm_camera_rig_update_projection takes one and writes it back. rasm_set_camera_grid draws a
 * reference grid in every shaded view of the camera (rasm_grid_init: disabled, the XZ plane through the origin, 1 unit
 * cells in levels of 10). */
RASM_C_API rasm_result      RASM_CALL rasm_camera_buttons_init(rasm_camera_buttons* buttons, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_set_camera_buttons(rasm_renderer* renderer, const rasm_camera_buttons* buttons);
RASM_C_API rasm_result      RASM_CALL rasm_camera_input_state_set_buttons(rasm_camera_input_state* state, const rasm_camera_buttons* buttons);
RASM_C_API rasm_result      RASM_CALL rasm_set_mouse_grab(rasm_renderer* renderer, rasm_window window, rasm_bool on);
RASM_C_API rasm_result      RASM_CALL rasm_camera_rig_update_projection(rasm_camera_rig* rig, rasm_camera_projection* projection, const rasm_camera_input* input);
RASM_C_API rasm_result      RASM_CALL rasm_grid_init(rasm_grid* grid, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_set_camera_grid(rasm_renderer* renderer, rasm_camera camera, const rasm_grid* grid);
RASM_C_API rasm_result      RASM_CALL rasm_get_camera_grid(rasm_renderer* renderer, rasm_camera camera, rasm_grid* grid);

/* Colormaps and point clouds. rasm_create_colormap makes a 256 x 1 colormap from 1 to RASM_COLORMAP_SIZE
 * linear colors, evenly spread, or from a preset; destroy it with rasm_destroy_texture. rasm_build_point_cloud_chunk
 * checks and builds a chunk's data on any thread (16-bit positions in the chunk's box, then a 16-bit scalar, then the
 * colors, then more scalars: 8 B a point, 4 B more with each of the two) in an order whose every prefix is an even sample, so a view draws only the first
 * points of a chunk small on screen; rasm_create_mesh_from_build uploads it. Draw it with a RASM_MATERIAL_TYPE_POINTS
 * material; a pick's feature is the point's index in desc's arrays. */
RASM_C_API rasm_texture     RASM_CALL rasm_create_colormap(rasm_renderer* renderer, const rasm_vec4* colors, uint32_t count);
RASM_C_API rasm_texture     RASM_CALL rasm_create_colormap_preset(rasm_renderer* renderer, rasm_colormap_preset preset);
RASM_C_API rasm_result      RASM_CALL rasm_point_cloud_chunk_desc_init(rasm_point_cloud_chunk_desc* desc, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_build_point_cloud_chunk(const rasm_point_cloud_chunk_desc* desc, rasm_mesh_build** build);

/* Small points by compute. With it on (the default, rasm_renderer_config's compute_points), a chunk whose
 * points are small (up to 6 pixels at its centre and 8 at its nearest point; 4 in an orthographic view, 2 under MSAA) is
 * written by a compute pass instead of drawn by triangles; the two take the same pixels. Off: every point by triangles. */
RASM_C_API rasm_result      RASM_CALL rasm_set_compute_points(rasm_renderer* renderer, rasm_bool on);
RASM_C_API rasm_bool        RASM_CALL rasm_get_compute_points(rasm_renderer* renderer);

/* Point cloud streaming. rasm_build_point_cloud_octree builds Potree's octree of points in doubles on any
 * thread: each node a sample of its cube (a point of each grid cell its points take), its children the detail it lacks.
 * Make each node a tile of a rasm_tile_streamer with RASM_TILE_REFINE_ADD and, when it is handed out, a chunk of
 * rasm_get_point_cloud_node_chunk (its arrays are the octree's, which must outlive the build) on an entity at the node's
 * centre. rasm_set_point_chunk_lod fades a chunk in and out by its prefix and lets an ADAPTIVE parent shrink as a finer
 * chunk fills its place. rasm_asset_loader_load_point_cloud reads a LAS file (1.0 to 1.4, point formats 0 to 10) with
 * RASM's own reader, or a LAZ file through LASzip, on the calling thread. A pick's feature on a node's entity is the
 * point's index in its chunk: the octree's indices[first_point + feature] is its index in the desc's arrays. */
RASM_C_API rasm_result      RASM_CALL rasm_point_chunk_lod_init(rasm_point_chunk_lod* lod, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_set_point_chunk_lod(rasm_renderer* renderer, rasm_entity entity, const rasm_point_chunk_lod* lod);
RASM_C_API rasm_result      RASM_CALL rasm_point_cloud_octree_desc_init(rasm_point_cloud_octree_desc* desc, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_build_point_cloud_octree(const rasm_point_cloud_octree_desc* desc, rasm_point_cloud_octree** octree);
RASM_C_API void             RASM_CALL rasm_point_cloud_octree_destroy(rasm_point_cloud_octree* octree);
RASM_C_API uint32_t         RASM_CALL rasm_get_point_cloud_node_count(const rasm_point_cloud_octree* octree);
RASM_C_API rasm_result      RASM_CALL rasm_get_point_cloud_node(const rasm_point_cloud_octree* octree, uint32_t node, rasm_point_cloud_node* record);
RASM_C_API rasm_result      RASM_CALL rasm_get_point_cloud_node_chunk(const rasm_point_cloud_octree* octree, uint32_t node, rasm_point_cloud_chunk_desc* desc);
RASM_C_API const uint32_t*  RASM_CALL rasm_get_point_cloud_octree_indices(const rasm_point_cloud_octree* octree, uint32_t* count);
RASM_C_API rasm_result      RASM_CALL rasm_point_cloud_load_options_init(rasm_point_cloud_load_options* options, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_asset_loader_load_point_cloud(rasm_asset_loader* loader, const char* path, const rasm_point_cloud_load_options* options, rasm_point_cloud** cloud);
RASM_C_API rasm_result      RASM_CALL rasm_get_point_cloud_info(const rasm_point_cloud* cloud, rasm_point_cloud_info* info);
RASM_C_API void             RASM_CALL rasm_point_cloud_destroy(rasm_point_cloud* cloud);

/* Instanced glyphs and data lines. rasm_build_glyph_chunk checks and builds a chunk's data on any thread
 * (16 B a glyph, 8 B more with orientations and 8 B more with scales); rasm_create_mesh_from_build uploads it. Draw it
 * with a RASM_MATERIAL_TYPE_GLYPHS material on an entity placed in doubles: each frame a compute pass culls every glyph
 * of the chunks in view (frustum, Hi-Z), picks the LOD of the shape by its size on screen, and one indirect draw draws
 * the visible ones. A pick's feature is the glyph's index in desc's arrays (RASM_PICK_HIT_GLYPH). rasm_build_glyph_shape
 * builds an arrow, a sphere or a cube with LODs (segments: 3 to 64 around); rasm_get_glyph_orientation turns +Y to a
 * direction. rasm_vector_add_data_lines adds lines with a color or a scalar per point, which a VECTOR material whose
 * vector_colors take SCALAR maps through its colormap. */
RASM_C_API rasm_result      RASM_CALL rasm_glyph_chunk_desc_init(rasm_glyph_chunk_desc* desc, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_build_glyph_chunk(const rasm_glyph_chunk_desc* desc, rasm_mesh_build** build);
RASM_C_API rasm_result      RASM_CALL rasm_build_glyph_shape(rasm_glyph_shape shape, uint32_t segments, rasm_mesh_build** build);
RASM_C_API rasm_quat        RASM_CALL rasm_get_glyph_orientation(rasm_vec3 direction);
RASM_C_API rasm_result      RASM_CALL rasm_vector_add_data_lines(rasm_vector_geometry* geometry, rasm_dvec3 origin, const rasm_dvec3* points, const uint32_t* line_sizes, uint32_t line_count, const rasm_line_shape* shape, const rasm_vector_placement* placement, const uint32_t* feature_ids, const uint32_t* colors, const float* scalars);

/* Offscreen export at any size. rasm_export_view starts a still of the view (its scene, camera, shadows,
 * bloom and anti-aliasing) at desc->width x desc->height: it is drawn in tiles, one jittered sample a frame, in the frames of
 * rasm_render_views after the application's views, and written to desc->path as it goes, so neither the device's
 * largest image nor memory bounds it. The camera is copied when it starts; the scene must hold still. Poll
 * rasm_get_export_progress; it never waits. rasm_take_export gives a DONE export's image (one kept in memory; image may
 * be NULL for a file) and forgets it; rasm_cancel_export stops one (its file is removed) or forgets a finished one. */
RASM_C_API rasm_result      RASM_CALL rasm_export_desc_init(rasm_export_desc* desc, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_export_progress_init(rasm_export_progress* progress, uint32_t size);
RASM_C_API rasm_export      RASM_CALL rasm_export_view(rasm_renderer* renderer, const rasm_view* view, const rasm_export_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_get_export_progress(rasm_renderer* renderer, rasm_export export_handle, rasm_export_progress* progress);
RASM_C_API rasm_result      RASM_CALL rasm_cancel_export(rasm_renderer* renderer, rasm_export export_handle);
RASM_C_API rasm_result      RASM_CALL rasm_take_export(rasm_renderer* renderer, rasm_export export_handle, rasm_image* image);

/* The render graph and custom passes. rasm_render_graph_execute is a whole frame, as rasm_render is:
 * input, the passes in their order, submit and present. A target from rasm_render_graph_create_render_target belongs
 * to the graph and goes with it; one without history or readable is transient and shares memory with others. A
 * rasm_shadow names a light's maps for rasm_render_graph_add_scene_passes of the same graph. Destroying the renderer
 * (or the engine) detaches its graphs: calls on them then fail, and rasm_render_graph_destroy still frees them. */
RASM_C_API rasm_result      RASM_CALL rasm_pass_desc_init(rasm_pass_desc* desc, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_shadow_desc_init(rasm_shadow_desc* desc, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_view_output_init(rasm_view_output* output, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_render_graph_create(rasm_renderer* renderer, rasm_render_graph** graph);
RASM_C_API void             RASM_CALL rasm_render_graph_destroy(rasm_render_graph* graph);
RASM_C_API rasm_render_target RASM_CALL rasm_render_graph_create_render_target(rasm_render_graph* graph, const rasm_render_target_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_render_graph_add_pass(rasm_render_graph* graph, const rasm_pass_desc* desc);
RASM_C_API rasm_shadow      RASM_CALL rasm_render_graph_add_shadow_passes(rasm_render_graph* graph, rasm_scene scene, rasm_camera camera, const rasm_shadow_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_render_graph_add_scene_passes(rasm_render_graph* graph, rasm_scene scene, rasm_camera camera, rasm_render_target target, const rasm_shadow* shadows, uint32_t shadow_count, const rasm_render_target* sampled, uint32_t sampled_count);
RASM_C_API rasm_render_target RASM_CALL rasm_render_graph_add_msaa_resolve_pass(rasm_render_graph* graph, rasm_render_target source, rasm_camera camera);
RASM_C_API rasm_render_target RASM_CALL rasm_render_graph_add_taa_pass(rasm_render_graph* graph, rasm_render_target source, rasm_camera camera);
RASM_C_API rasm_render_target RASM_CALL rasm_render_graph_add_bloom_passes(rasm_render_graph* graph, rasm_render_target source, rasm_camera camera);
RASM_C_API rasm_result      RASM_CALL rasm_render_graph_add_tone_map_pass(rasm_render_graph* graph, rasm_render_target source, rasm_camera camera, rasm_render_target bloom, const rasm_view_output* output);
RASM_C_API rasm_result      RASM_CALL rasm_render_graph_add_ui_pass(rasm_render_graph* graph, const rasm_render_target* shown, uint32_t shown_count);
RASM_C_API rasm_result      RASM_CALL rasm_render_graph_compile(rasm_render_graph* graph);
RASM_C_API rasm_result      RASM_CALL rasm_render_graph_execute(rasm_render_graph* graph, rasm_camera camera);
RASM_C_API uint32_t         RASM_CALL rasm_render_graph_dump(rasm_render_graph* graph, char* buffer, uint32_t capacity);

/* Commands, only inside a pass callback, with the rasm_commands it was given. A call that does not fit the
 * pass records nothing and returns RASM_ERROR_INVALID_ARGUMENT: a draw in a compute pass or a dispatch in a graphics one,
 * no pipeline bound, a graphics pipeline made for other formats or samples than the pass writes, push constants past
 * RASM_PUSH_CONSTANTS_SIZE, an index buffer without RASM_BUFFER_USAGE_INDEX or an indirect one without
 * RASM_BUFFER_USAGE_INDIRECT, an offset not aligned or reading past the buffer, a stride under 20 bytes, a timer this
 * callback did not begin. Each pass starts with no pipeline, the viewport and scissor over all of its output and
 * RASM_CULL_MODE_NONE. Binding a pipeline binds RASM's bindless set too. A timer left open ends with the pass; its
 * milliseconds come with rasm_get_gpu_timer_ms a few frames later. */
RASM_C_API rasm_result      RASM_CALL rasm_cmd_get_info(rasm_commands* commands, rasm_pass_info* info);
RASM_C_API rasm_result      RASM_CALL rasm_cmd_bind_pipeline(rasm_commands* commands, rasm_pipeline pipeline);
RASM_C_API rasm_result      RASM_CALL rasm_cmd_push_constants(rasm_commands* commands, const void* data, uint32_t size, uint32_t offset);
RASM_C_API rasm_result      RASM_CALL rasm_cmd_set_viewport(rasm_commands* commands, float x, float y, float width, float height, float min_depth, float max_depth);
RASM_C_API rasm_result      RASM_CALL rasm_cmd_set_scissor(rasm_commands* commands, int32_t x, int32_t y, uint32_t width, uint32_t height);
RASM_C_API rasm_result      RASM_CALL rasm_cmd_set_cull_mode(rasm_commands* commands, rasm_cull_mode cull_mode);
RASM_C_API rasm_result      RASM_CALL rasm_cmd_draw(rasm_commands* commands, uint32_t vertex_count, uint32_t instance_count);
RASM_C_API rasm_result      RASM_CALL rasm_cmd_bind_index_buffer(rasm_commands* commands, rasm_buffer buffer, uint64_t offset, rasm_format index_format);
RASM_C_API rasm_result      RASM_CALL rasm_cmd_draw_indexed(rasm_commands* commands, uint32_t index_count, uint32_t instance_count, uint32_t vertex_offset, uint32_t first_index, uint32_t first_instance);
RASM_C_API rasm_result      RASM_CALL rasm_cmd_draw_indexed_indirect(rasm_commands* commands, rasm_buffer buffer, uint64_t offset, uint32_t draw_count, uint32_t stride);
RASM_C_API rasm_result      RASM_CALL rasm_cmd_draw_indexed_indirect_count(rasm_commands* commands, rasm_buffer buffer, uint64_t offset, rasm_buffer count_buffer, uint64_t count_offset, uint32_t max_draw_count, uint32_t stride);
RASM_C_API rasm_result      RASM_CALL rasm_cmd_dispatch(rasm_commands* commands, uint32_t group_count_x, uint32_t group_count_y, uint32_t group_count_z);
RASM_C_API rasm_result      RASM_CALL rasm_cmd_dispatch_indirect(rasm_commands* commands, rasm_buffer buffer, uint64_t offset);
RASM_C_API rasm_result      RASM_CALL rasm_cmd_memory_barrier(rasm_commands* commands, rasm_pipeline_stage before, rasm_pipeline_stage after);
RASM_C_API uint32_t         RASM_CALL rasm_cmd_begin_gpu_timer(rasm_commands* commands, const char* name);
RASM_C_API rasm_result      RASM_CALL rasm_cmd_end_gpu_timer(rasm_commands* commands, uint32_t timer);

/* Buffers, pipelines, bindless slots and GPU timers. rasm_write_buffer writes a host-visible buffer at
 * once (a frame in flight may still read it: keep one per frame slot, or write only what no frame reads) and a
 * device-local one through the next frame's uploads, in order with the frames. A render target's textures change with
 * the frame slot: ask for them every frame, in the pass callback, where _color is what this frame writes and
 * _previous_color what the frame before wrote. The GPU timers are the last measured frame's, and the first call turns
 * measuring on. */
RASM_C_API rasm_result      RASM_CALL rasm_buffer_desc_init(rasm_buffer_desc* desc, uint32_t size);
RASM_C_API rasm_buffer      RASM_CALL rasm_create_buffer(rasm_renderer* renderer, const rasm_buffer_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_destroy_buffer(rasm_renderer* renderer, rasm_buffer buffer);
RASM_C_API rasm_result      RASM_CALL rasm_write_buffer(rasm_renderer* renderer, rasm_buffer buffer, const void* data, uint64_t size, uint64_t offset);
RASM_C_API rasm_result      RASM_CALL rasm_read_buffer(rasm_renderer* renderer, rasm_buffer buffer, void* data, uint64_t size, uint64_t offset);
RASM_C_API uint64_t         RASM_CALL rasm_get_gpu_reference(rasm_renderer* renderer, rasm_buffer buffer);
RASM_C_API rasm_result      RASM_CALL rasm_pipeline_desc_init(rasm_pipeline_desc* desc, uint32_t size);
RASM_C_API rasm_pipeline    RASM_CALL rasm_create_pipeline(rasm_renderer* renderer, const rasm_pipeline_desc* desc);
RASM_C_API uint32_t         RASM_CALL rasm_get_bindless_texture_index(rasm_renderer* renderer, rasm_texture texture);
RASM_C_API uint32_t         RASM_CALL rasm_add_bindless_texture(rasm_renderer* renderer, rasm_texture texture, rasm_sampler_type sampler);
RASM_C_API rasm_texture     RASM_CALL rasm_get_render_target_color(rasm_renderer* renderer, rasm_render_target target, uint32_t attachment);
RASM_C_API rasm_texture     RASM_CALL rasm_get_previous_render_target_color(rasm_renderer* renderer, rasm_render_target target, uint32_t attachment);
RASM_C_API rasm_texture     RASM_CALL rasm_get_render_target_depth(rasm_renderer* renderer, rasm_render_target target);
RASM_C_API uint32_t         RASM_CALL rasm_get_render_target_storage_index(rasm_renderer* renderer, rasm_render_target target, uint32_t attachment);
RASM_C_API uint32_t         RASM_CALL rasm_get_gpu_timer_count(rasm_renderer* renderer);
RASM_C_API uint32_t         RASM_CALL rasm_get_gpu_timer_name(rasm_renderer* renderer, uint32_t index, char* buffer, uint32_t capacity);
RASM_C_API float            RASM_CALL rasm_get_gpu_timer_ms(rasm_renderer* renderer, uint32_t index);

/* Debug views and the buffer inspector. A debug view draws every
 * shaded view of the frame its way, from the next frame on. Frozen culling keeps the frustum and the LOD camera of the
 * frame it froze in, so flying away shows what was culled. rasm_set_inspection picks what the RASM window's Buffers
 * section shows, as picking it there does, and copies the target's name; rasm_get_inspection writes the pick into
 * *inspection with its name copied into target_buffer (target then points to it), cut to capacity - 1 bytes, and
 * returns the name's full length. */
RASM_C_API rasm_result      RASM_CALL rasm_set_debug_view(rasm_renderer* renderer, rasm_debug_view view);
RASM_C_API rasm_debug_view  RASM_CALL rasm_get_debug_view(rasm_renderer* renderer);
RASM_C_API rasm_result      RASM_CALL rasm_set_culling_frozen(rasm_renderer* renderer, rasm_bool frozen);
RASM_C_API rasm_result      RASM_CALL rasm_set_meshlet_path(rasm_renderer* renderer, rasm_meshlet_path path);
RASM_C_API rasm_meshlet_path RASM_CALL rasm_get_meshlet_path(rasm_renderer* renderer);
RASM_C_API rasm_result      RASM_CALL rasm_inspection_init(rasm_inspection* inspection, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_set_inspection(rasm_renderer* renderer, const rasm_inspection* inspection);
RASM_C_API uint32_t         RASM_CALL rasm_get_inspection(rasm_renderer* renderer, rasm_inspection* inspection, char* target_buffer, uint32_t capacity);

/* The UI. They need the UI (rasm_renderer_config's ui) and fail without it. RASM ships no Dear ImGui
 * wrapper: a binding brings its own (cimgui, ImGui.NET, imgui-rs), of RASM's version (rasm_get_imgui_version) and
 * built with the same imconfig.h and defines (IMGUI_DISABLE_OBSOLETE_FUNCTIONS, the 16-bit ImDrawIdx). Before its
 * first ImGui call it checks that with rasm_check_imgui_layout (IMGUI_CHECKVERSION's sizes; RASM_ERROR_FAILED names
 * the first difference), then calls its own SetAllocatorFunctions with rasm_get_imgui_allocator_functions' and
 * SetCurrentContext with rasm_get_imgui_context's, so its copy of ImGui draws into RASM's frame. A NULL callback
 * removes it. rasm_get_ui_texture gives the ImTextureID that shows a texture with ImGui's Image, or 0 while it loads.
 * rasm_get_imgui_version writes IMGUI_VERSION_NUM to *version_num when it is not NULL and returns IMGUI_VERSION, a
 * string that lives as long as the library, or NULL in a build without Dear ImGui. */
RASM_C_API rasm_result      RASM_CALL rasm_set_ui_callback(rasm_renderer* renderer, rasm_ui_callback callback, void* user_data);
RASM_C_API uint64_t         RASM_CALL rasm_get_ui_texture(rasm_renderer* renderer, rasm_texture texture);
RASM_C_API void*            RASM_CALL rasm_get_imgui_context(rasm_renderer* renderer);
RASM_C_API rasm_result      RASM_CALL rasm_get_imgui_allocator_functions(rasm_imgui_alloc_func* alloc_func, rasm_imgui_free_func* free_func, void** user_data);
RASM_C_API const char*      RASM_CALL rasm_get_imgui_version(uint32_t* version_num);
RASM_C_API rasm_result      RASM_CALL rasm_check_imgui_layout(const char* version, uint64_t io_size, uint64_t style_size, uint64_t vec2_size, uint64_t vec4_size, uint64_t draw_vert_size, uint64_t draw_idx_size);

/* Scene files (rasm_c only; rasm_get_animation_time is in both libraries). rasm_scene_save writes a scene as a .rscene file: its entities, application
 * materials, cameras, lights, environment, animations and morph weights, every asset named by its source path against
 * the loader's asset_root (and cooked_root maps it at load). It fails with RASM_ERROR_FAILED, and a last error that
 * names everything a file can't name (a mesh or texture made in code without a file), unless skip_unsaved. A mesh made
 * in code is written with rasm_save_mesh_file before rasm_create_mesh_from_build takes its build, and mesh_files gives
 * the path the scene names it by. rasm_scene_load checks the whole file first, makes a new scene and gives the
 * objects it made in *loaded, in the file's order; a bad file or a missing asset makes nothing (RASM_ERROR_FAILED).
 * The get calls write up to capacity handles and return how many there are. rasm_destroy_loaded_scene destroys the
 * scene, entities, cameras, lights, materials and environment the load made (the meshes and textures stay in the
 * loader's cache); rasm_loaded_scene_destroy frees the list only.
 * rasm_get_animation_time gives the clock rasm_set_animation_time set. */
typedef struct rasm_loaded_scene    rasm_loaded_scene;

typedef struct rasm_scene_mesh_file
{
    rasm_mesh                       mesh;
    const char*                     path;                                      /* against the loader's asset_root */
} rasm_scene_mesh_file;

typedef struct rasm_scene_save_options
{
    uint32_t                        size;
    const rasm_scene_mesh_file*     mesh_files;
    uint32_t                        mesh_file_count;
    rasm_bool                       skip_unsaved;                              /* RASM_FALSE by default */
} rasm_scene_save_options;

RASM_C_API rasm_result      RASM_CALL rasm_scene_save_options_init(rasm_scene_save_options* options, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_save_mesh_file(const char* path, const rasm_mesh_build* build);
RASM_C_API rasm_result      RASM_CALL rasm_scene_save(rasm_renderer* renderer, rasm_asset_loader* loader, rasm_scene scene, const char* path, const rasm_scene_save_options* options);
RASM_C_API rasm_result      RASM_CALL rasm_scene_load(rasm_renderer* renderer, rasm_asset_loader* loader, const char* path, rasm_loaded_scene** loaded);
RASM_C_API rasm_scene       RASM_CALL rasm_loaded_scene_get_scene(const rasm_loaded_scene* loaded);
RASM_C_API uint32_t         RASM_CALL rasm_loaded_scene_get_entities(const rasm_loaded_scene* loaded, rasm_entity* entities, uint32_t capacity);
RASM_C_API uint32_t         RASM_CALL rasm_loaded_scene_get_cameras(const rasm_loaded_scene* loaded, rasm_camera* cameras, uint32_t capacity);
RASM_C_API uint32_t         RASM_CALL rasm_loaded_scene_get_lights(const rasm_loaded_scene* loaded, rasm_light* lights, uint32_t capacity);
RASM_C_API uint32_t         RASM_CALL rasm_loaded_scene_get_materials(const rasm_loaded_scene* loaded, rasm_material* materials, uint32_t capacity);
RASM_C_API uint32_t         RASM_CALL rasm_loaded_scene_get_meshes(const rasm_loaded_scene* loaded, rasm_mesh* meshes, uint32_t capacity);
RASM_C_API uint32_t         RASM_CALL rasm_loaded_scene_get_textures(const rasm_loaded_scene* loaded, rasm_texture* textures, uint32_t capacity);
RASM_C_API rasm_environment RASM_CALL rasm_loaded_scene_get_environment(const rasm_loaded_scene* loaded);
RASM_C_API rasm_entity      RASM_CALL rasm_loaded_scene_find_entity(const rasm_loaded_scene* loaded, const char* name);
RASM_C_API rasm_result      RASM_CALL rasm_destroy_loaded_scene(rasm_renderer* renderer, rasm_loaded_scene* loaded);
RASM_C_API void             RASM_CALL rasm_loaded_scene_destroy(rasm_loaded_scene* loaded);
RASM_C_API double           RASM_CALL rasm_get_animation_time(rasm_renderer* renderer);

/* Animation playback (both libraries). An entity plays up to RASM_MAX_ANIMATION_TRACKS clips (tracks)
 * on RASM_MAX_ANIMATION_LAYERS layers. rasm_play_animation puts a clip on play->layer and, with cross_fade, fades the
 * layer's other tracks out over fade_time (0: at once); its loop is RASM_ANIMATION_LOOP_* (CLAMP holds the
 * last pose). A layer blends its tracks by their weights and covers the layers
 * below by its weight (rasm_set_animation_layer): OVERRIDE replaces their pose, ADDITIVE adds its clips' change from
 * their first key; mask_node (rasm_find_animation_node, -1 for every node) limits it to that node and those below.
 * rasm_set_animation_speed keeps the pose (0 pauses), rasm_seek_animation jumps the layer's newest track,
 * rasm_set_animation_weight fades the layer's newest track of a clip to a weight. rasm_set_animation_events gives a
 * clip's events (a time and the caller's id); each rasm_set_animation_time that moves the clock forwards fills the list
 * rasm_get_animation_event_count / rasm_get_animation_event read, by entity, then layer, then clock, until the next
 * one. rasm_get_animation_state gives a layer's newest track at the clock now (RASM_ERROR_FAILED with none). */
#define RASM_MAX_ANIMATION_LAYERS   4
#define RASM_MAX_ANIMATION_TRACKS   8

typedef uint32_t                    rasm_animation_blend;
enum
{
    RASM_ANIMATION_BLEND_OVERRIDE   = 0,
    RASM_ANIMATION_BLEND_ADDITIVE   = 1,
};

typedef struct rasm_animation_layer
{
    uint32_t                        size;
    float                           weight;                                    /* 0 to 1, 1 by default */
    float                           fade_time;                                 /* seconds to reach weight */
    rasm_animation_blend            blend;
    int32_t                         mask_node;                                 /* -1 (the default): every node */
} rasm_animation_layer;

typedef struct rasm_animation_event
{
    float                           time;                                      /* the clip's time */
    uint32_t                        id;                                        /* the caller's */
} rasm_animation_event;

typedef struct rasm_animation_event_hit
{
    uint32_t                        size;
    rasm_entity                     entity;
    uint32_t                        layer;
    uint32_t                        clip;
    uint32_t                        id;
    float                           clip_time;
    double                          clock;                                     /* when the clip passed it, on the animation clock */
    float                           weight;                                    /* the track's weight times its layer's, then */
} rasm_animation_event_hit;

typedef struct rasm_animation_state
{
    uint32_t                        size;
    rasm_bool                       playing;                                   /* RASM_FALSE once it ended or faded out for good */
    uint32_t                        clip;
    float                           clip_time;
    float                           speed;
    float                           weight;                                    /* the track's weight times its layer's */
    rasm_animation_loop             loop;
    uint32_t                        track_count;                               /* the layer's tracks, fading ones too */
} rasm_animation_state;

RASM_C_API rasm_result      RASM_CALL rasm_animation_layer_init(rasm_animation_layer* layer, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_stop_animation_layer(rasm_renderer* renderer, rasm_entity entity, uint32_t layer, float fade_time);
RASM_C_API rasm_result      RASM_CALL rasm_set_animation_layer(rasm_renderer* renderer, rasm_entity entity, uint32_t layer, const rasm_animation_layer* desc);
RASM_C_API rasm_result      RASM_CALL rasm_set_animation_speed(rasm_renderer* renderer, rasm_entity entity, uint32_t layer, float speed);
RASM_C_API rasm_result      RASM_CALL rasm_seek_animation(rasm_renderer* renderer, rasm_entity entity, uint32_t layer, float clip_time);
RASM_C_API rasm_result      RASM_CALL rasm_set_animation_weight(rasm_renderer* renderer, rasm_entity entity, uint32_t layer, uint32_t clip, float weight, float fade_time);
RASM_C_API rasm_result      RASM_CALL rasm_get_animation_state(rasm_renderer* renderer, rasm_entity entity, uint32_t layer, rasm_animation_state* state);
RASM_C_API rasm_result      RASM_CALL rasm_set_animation_events(rasm_renderer* renderer, rasm_mesh mesh, uint32_t clip, const rasm_animation_event* events, uint32_t count);
RASM_C_API uint32_t         RASM_CALL rasm_get_animation_event_count(rasm_renderer* renderer);
RASM_C_API rasm_result      RASM_CALL rasm_get_animation_event(rasm_renderer* renderer, uint32_t index, rasm_animation_event_hit* hit);
RASM_C_API uint32_t         RASM_CALL rasm_get_animation_node_count(rasm_renderer* renderer, rasm_mesh mesh);
RASM_C_API uint32_t         RASM_CALL rasm_get_animation_node_name(rasm_renderer* renderer, rasm_mesh mesh, uint32_t index, char* buffer, uint32_t capacity);
RASM_C_API int32_t          RASM_CALL rasm_find_animation_node(rasm_renderer* renderer, rasm_mesh mesh, const char* name);

/* Attachments, pose queries and root motion (both libraries). rasm_attach_entity makes the child's
 * transform local to a node of the parent (rasm_find_animation_node), which the Animate pass follows on the GPU every
 * frame; a child plays no animation of its own, and attachments do not chain. rasm_detach_entity leaves the child where
 * it is now, as does destroying the parent. rasm_get_animation_node_transform gives a node's world matrix at the
 * animation clock now, sampled on the CPU by the rules the GPU poses with. rasm_set_root_motion keeps a node's
 * translation at each clip's first key in the pose (-1: none); rasm_take_root_motion gives its travel since the last
 * call, in world space, for the caller to move the entity by. */
typedef struct rasm_dmat4           { double m[16]; } rasm_dmat4;               /* column-major */

RASM_C_API rasm_result      RASM_CALL rasm_attach_entity(rasm_renderer* renderer, rasm_entity child, rasm_entity parent, int32_t node);
RASM_C_API rasm_result      RASM_CALL rasm_detach_entity(rasm_renderer* renderer, rasm_entity child);
RASM_C_API rasm_result      RASM_CALL rasm_get_attachment(rasm_renderer* renderer, rasm_entity child, rasm_entity* parent, int32_t* node);
RASM_C_API rasm_result      RASM_CALL rasm_get_animation_node_transform(rasm_renderer* renderer, rasm_entity entity, int32_t node, rasm_dmat4* world);
RASM_C_API rasm_result      RASM_CALL rasm_set_root_motion(rasm_renderer* renderer, rasm_entity entity, int32_t node);
RASM_C_API rasm_result      RASM_CALL rasm_take_root_motion(rasm_renderer* renderer, rasm_entity entity, rasm_dvec3* motion);

/* GPU particles (both libraries). An emitter spawns particles in a scene on the animation clock
 * (rasm_set_animation_time), by rate and bursts, from a point, a ball, a box, a cone or a mesh's triangles (by area),
 * each particle at its own time inside the frame where the emitter was then. Its ring of capacity slots (rounded up to
 * groups of 256) is part of one pool of rasm_renderer_config::max_particles: when it is full, the oldest go first. The GPU
 * moves them (gravity, drag, curl noise, a bounce off or an end at the depth the scene's first view saw two frames
 * before) and draws camera-facing quads: ADDITIVE, WEIGHTED (with the see-through surfaces) or SORTED (back to front
 * with the view's other sorted particles), soft where they meet the scene. The same desc and clock give the same
 * particles on every run. rasm_update_particle_emitter keeps the live particles (a new capacity starts it over; a new
 * transform or parent is a jump); rasm_set_particle_emitter_transform moves it along, so its next step spawns on the
 * way. With a parent the transform is local to the parent's node (-1: the entity), sampled on the CPU each frame. The
 * mesh arrays are copied; rasm_get_particle_emitter's point at that copy, valid until the emitter changes or goes. */
#define RASM_MAX_PARTICLE_BURSTS        8
#define RASM_MAX_PARTICLE_CURVE_KEYS    8

typedef struct rasm_particle_emitter { uint64_t id; } rasm_particle_emitter;

typedef uint32_t                    rasm_particle_shape;
enum
{
    RASM_PARTICLE_SHAPE_POINT       = 0,
    RASM_PARTICLE_SHAPE_SPHERE      = 1,                                       /* in a ball of radius shape_size.x */
    RASM_PARTICLE_SHAPE_BOX         = 2,                                       /* in a box of half sizes shape_size */
    RASM_PARTICLE_SHAPE_CONE        = 3,                                       /* on a disc of radius shape_size.x, up +Y inside cone_angle */
    RASM_PARTICLE_SHAPE_MESH        = 4,                                       /* on mesh_positions / mesh_indices, by area */
};

typedef uint32_t                    rasm_particle_blend;
enum
{
    RASM_PARTICLE_BLEND_ADDITIVE    = 0,
    RASM_PARTICLE_BLEND_WEIGHTED    = 1,
    RASM_PARTICLE_BLEND_SORTED      = 2,
};

typedef uint32_t                    rasm_particle_collision;
enum
{
    RASM_PARTICLE_COLLISION_NONE    = 0,
    RASM_PARTICLE_COLLISION_BOUNCE  = 1,
    RASM_PARTICLE_COLLISION_DIE     = 2,
};

typedef struct rasm_particle_burst
{
    float                           time;                                      /* seconds after the emitter starts */
    uint32_t                        count;
    uint32_t                        cycles;                                    /* 0: forever */
    float                           interval;
} rasm_particle_burst;

typedef struct rasm_particle_color_key
{
    float                           time;                                      /* 0 at birth, 1 at death */
    rasm_vec4                       color;                                     /* linear color and alpha */
} rasm_particle_color_key;

typedef struct rasm_particle_size_key
{
    float                           time;
    float                           size;                                      /* times the start size */
} rasm_particle_size_key;

typedef struct rasm_particle_emitter_desc
{
    uint32_t                        size;
    rasm_transform                  transform;                                 /* world, or local to the parent's node */
    rasm_entity                     parent;                                    /* 0: none */
    int32_t                         node;                                      /* -1 (the default): the parent entity itself */
    uint32_t                        capacity;                                  /* 1024 by default */
    uint32_t                        seed;
    float                           rate;                                      /* particles per second, 10 by default */
    rasm_particle_burst             bursts[RASM_MAX_PARTICLE_BURSTS];
    uint32_t                        burst_count;
    rasm_particle_shape             shape;
    rasm_vec3                       shape_size;
    float                           cone_angle;                                /* radians from +Y */
    const rasm_vec3*                mesh_positions;
    uint32_t                        mesh_vertex_count;
    const uint32_t*                 mesh_indices;                              /* three per triangle */
    uint32_t                        mesh_index_count;
    rasm_vec2                       speed;                                     /* m/s, min and max */
    rasm_vec2                       lifetime;                                  /* seconds, min and max */
    rasm_vec2                       particle_size;                             /* m, the quad's width at birth, min and max */
    rasm_vec2                       spin;                                      /* radians per second, min and max */
    rasm_bool                       random_rotation;
    float                           inherit_velocity;
    rasm_vec3                       gravity;
    float                           drag;
    float                           noise_strength;
    float                           noise_scale;
    float                           noise_speed;
    rasm_particle_collision         collision;
    float                           bounce;
    rasm_particle_blend             blend;
    rasm_texture                    texture;                                   /* sRGB color and alpha; 0: a soft round dot */
    uint32_t                        flipbook_columns;
    uint32_t                        flipbook_rows;
    uint32_t                        flipbook_frames;                           /* 0: columns * rows */
    float                           flipbook_fps;                              /* 0: the frames span the particle's life */
    rasm_particle_color_key         colors[RASM_MAX_PARTICLE_CURVE_KEYS];
    uint32_t                        color_count;                               /* 0: white */
    rasm_particle_size_key          sizes[RASM_MAX_PARTICLE_CURVE_KEYS];
    uint32_t                        size_count;                                /* 0: 1 over the whole life */
    float                           intensity;
    float                           softness;                                  /* m; 0: hard */
    float                           stretch;                                   /* s: along the velocity, speed * stretch */
} rasm_particle_emitter_desc;

RASM_C_API rasm_result      RASM_CALL rasm_particle_emitter_desc_init(rasm_particle_emitter_desc* desc, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_create_particle_emitter(rasm_renderer* renderer, rasm_scene scene, const rasm_particle_emitter_desc* desc, rasm_particle_emitter* emitter);
RASM_C_API rasm_result      RASM_CALL rasm_update_particle_emitter(rasm_renderer* renderer, rasm_particle_emitter emitter, const rasm_particle_emitter_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_set_particle_emitter_transform(rasm_renderer* renderer, rasm_particle_emitter emitter, const rasm_transform* transform);
RASM_C_API rasm_result      RASM_CALL rasm_get_particle_emitter(rasm_renderer* renderer, rasm_particle_emitter emitter, rasm_particle_emitter_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_destroy_particle_emitter(rasm_renderer* renderer, rasm_particle_emitter emitter);
/* the emitters a scene file made, in the file's order, as rasm_loaded_scene_get_lights gives its lights. */
RASM_C_API uint32_t         RASM_CALL rasm_loaded_scene_get_emitters(const rasm_loaded_scene* loaded, rasm_particle_emitter* emitters, uint32_t capacity);

/* Decals (both libraries). A decal paints the opaque and MASK surfaces inside an oriented box of a scene,
 * projected along the box's -Z: its image's right is +X and its up +Y. The albedo (sRGB, its alpha the decal's shape)
 * times the tint, a tangent-space normal map in the box's frame (+Y up, as glTF) and an occlusion-roughness-metallic map
 * (UNORM) replace the surface's, faded where the surface turns away from +Z (angle_fade_start to angle_fade_end, radians)
 * and by the distance to the camera (fade_start to fade_end, m; fade_end 0: never). A higher priority is on top; the same
 * priority: the later decal. Decals are binned into the light clusters, RASM_MAX_CLUSTER_DECALS per cluster (more drop
 * the lowest priorities first); a scene without decals costs nothing more. A decal shows once its textures are loaded. An
 * entity's surfaces take decals as rasm_set_receives_decals says: AUTO (the default) is ON, but OFF for a skinned, morphed
 * or animated mesh, whose surface moves under the box. Scene files keep decals (their textures by path) and the setting. */
#define RASM_MAX_CLUSTER_DECALS         32

typedef struct rasm_decal { uint64_t id; } rasm_decal;

typedef uint32_t                    rasm_decal_receive;
enum
{
    RASM_DECAL_RECEIVE_AUTO         = 0,
    RASM_DECAL_RECEIVE_ON           = 1,
    RASM_DECAL_RECEIVE_OFF          = 2,
};

typedef struct rasm_decal_desc
{
    uint32_t                        size;
    rasm_dvec3                      position;                                  /* the box's center, world */
    rasm_quat                       rotation;
    rasm_vec3                       half_extents;                              /* m, half the box's size along its X, Y and Z; 0.5 by default */
    rasm_texture                    albedo;                                    /* sRGB color and alpha; 0: the tint alone */
    rasm_texture                    normal;                                    /* UNORM tangent-space normal map; 0: the surface's */
    rasm_texture                    orm;                                       /* UNORM occlusion, roughness, metallic; 0: the surface's */
    rasm_vec4                       tint;                                      /* linear color times the albedo; w: how much of it covers; 1 by default */
    float                           opacity;                                   /* times everything the decal changes; 1 by default */
    float                           normal_strength;                           /* the normal map's x and y times this; 1 by default */
    float                           orm_strength;                              /* how far its occlusion, roughness and metallic replace the surface's; 1 */
    float                           angle_fade_start;                          /* radians from +Z; 60 degrees by default */
    float                           angle_fade_end;                            /* 80 degrees by default; at most pi / 2 */
    float                           fade_start;                                /* m from the camera */
    float                           fade_end;                                  /* 0 (the default): it never fades */
    int32_t                         priority;
} rasm_decal_desc;

RASM_C_API rasm_result      RASM_CALL rasm_decal_desc_init(rasm_decal_desc* desc, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_create_decal(rasm_renderer* renderer, rasm_scene scene, const rasm_decal_desc* desc, rasm_decal* decal);
RASM_C_API rasm_result      RASM_CALL rasm_update_decal(rasm_renderer* renderer, rasm_decal decal, const rasm_decal_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_get_decal(rasm_renderer* renderer, rasm_decal decal, rasm_decal_desc* desc);
RASM_C_API rasm_result      RASM_CALL rasm_destroy_decal(rasm_renderer* renderer, rasm_decal decal);
RASM_C_API rasm_result      RASM_CALL rasm_set_receives_decals(rasm_renderer* renderer, rasm_entity entity, rasm_decal_receive receive);
/* What AUTO resolves to for the entity's mesh, or the setting. */
RASM_C_API rasm_result      RASM_CALL rasm_get_receives_decals(rasm_renderer* renderer, rasm_entity entity, rasm_bool* receives);
/* The decals a scene file made, in the file's order. */
RASM_C_API uint32_t         RASM_CALL rasm_loaded_scene_get_decals(const rasm_loaded_scene* loaded, rasm_decal* decals, uint32_t capacity);

/* Clip planes (both libraries). Every shaded view of a camera, and its picks, keep only what lies on the
 * side each plane's normal points to, so the planes together keep one convex region. A mesh is cut at the pixel, a point
 * or a label is kept or dropped whole, by its center or its anchor. Shadows, particles, the sky and the grid are not
 * cut, and rasm_material_desc's clipped takes a material out of it. rasm_set_camera_clip_planes with count 0 cuts nothing (planes may then be NULL); a plane that is not finite or
 * whose normal is 0 is RASM_ERROR_INVALID_ARGUMENT, and the camera keeps the planes it had. rasm_get_camera_clip_planes
 * returns how many the camera has and writes at most capacity of them. rasm_make_clip_box writes the six planes that
 * keep the inside of a box: half_size along its own X, Y and Z from center. */
#define RASM_MAX_CLIP_PLANES            8

typedef struct rasm_clip_plane
{
    rasm_dvec3                      point;                                     /* world: any point of the plane */
    rasm_vec3                       normal;                                    /* toward the side that is kept; its length does not matter, but for 0 */
} rasm_clip_plane;

RASM_C_API rasm_result      RASM_CALL rasm_set_camera_clip_planes(rasm_renderer* renderer, rasm_camera camera, const rasm_clip_plane* planes, uint32_t count);
RASM_C_API uint32_t         RASM_CALL rasm_get_camera_clip_planes(rasm_renderer* renderer, rasm_camera camera, rasm_clip_plane* planes, uint32_t capacity);
RASM_C_API rasm_result      RASM_CALL rasm_make_clip_box(rasm_dvec3 center, rasm_dvec3 half_size, rasm_quat orientation, rasm_clip_plane planes[6]);

/* A camera that follows what is under the pointer (both libraries). rasm_take_camera_input is
 * rasm_camera_input_state_take for a rig of the application's that moves view's camera: a small pick finds what the view
 * shows under the pointer when the wheel turns or a pan starts, and input's point is that, so a perspective track ball
 * pans and zooms at it, a few frames later with nothing lost. The built-in controller does the same. Call it once a
 * frame, after rasm_poll_events. rasm_camera_input_state_restart drops what still waits for an answer: call it after
 * giving the camera another pose. */
RASM_C_API rasm_result      RASM_CALL rasm_take_camera_input(rasm_renderer* renderer, rasm_camera_input_state* state, const rasm_camera_rig* rig, const rasm_view* view, rasm_camera_input* input);
RASM_C_API rasm_result      RASM_CALL rasm_camera_input_state_restart(rasm_camera_input_state* state);

/* A tile streamer with several scenes (both libraries), for views that need other detail, as a main view
 * and a map beside it: each scene has its own tiles to draw, and a tile that several want is loaded and held once.
 * rasm_tile_streamer_add_scene gives the streamer another scene, and puts only tiles in it: its lights and the rest are
 * yours to add. Each frame, after rasm_tile_streamer_set_views with the views of all its scenes, walk your tree once for
 * each scene with the scene's screen error, and give the cuts to rasm_tile_streamer_update_cuts in place of
 * rasm_tile_streamer_update, one at most for a scene; a scene with no cut there draws no tile. The screen error is 0,
 * and no tile is drawn, in a scene that is not the streamer's. */
typedef struct rasm_tile_cut
{
    rasm_scene                      scene;
    const rasm_tile*                tiles;                                     /* the tiles to draw; NULL when tile_count is 0 */
    uint32_t                        tile_count;
} rasm_tile_cut;

RASM_C_API rasm_result      RASM_CALL rasm_tile_streamer_add_scene(rasm_tile_streamer* streamer, rasm_scene scene);
RASM_C_API double           RASM_CALL rasm_tile_streamer_get_scene_screen_error(rasm_tile_streamer* streamer, rasm_scene scene, rasm_dvec3 center, double radius, double geometric_error);
RASM_C_API double           RASM_CALL rasm_tile_streamer_get_scene_tile_screen_error(rasm_tile_streamer* streamer, rasm_scene scene, rasm_tile tile);
RASM_C_API rasm_result      RASM_CALL rasm_tile_streamer_update_cuts(rasm_tile_streamer* streamer, const rasm_tile_cut* cuts, uint32_t cut_count);
RASM_C_API rasm_bool        RASM_CALL rasm_tile_streamer_is_tile_drawn_in(rasm_tile_streamer* streamer, rasm_scene scene, rasm_tile tile);

/* Ambient occlusion (both libraries): corners, contacts and narrow gaps get less of the light from all around (the
 * environment's and the ambient light), found from a view's depth. It is on where the renderer config's or the view's
 * ambient_occlusion says so, and in a graph of your own with rasm_render_graph_add_occluded_scene_passes, which is
 * rasm_render_graph_add_scene_passes with it. The camera says how: rasm_set_camera_ambient_occlusion refuses a radius
 * that is not above 0 and a strength outside 0 to 1, and the camera keeps what it had. */
typedef struct rasm_ambient_occlusion
{
    uint32_t                        size;
    float                           radius;                                    /* how far a surface looks for what hides its light, in world units; 0.5 by default */
    float                           strength;                                  /* 0 to 1, the share of the occlusion that counts; 1 by default */
} rasm_ambient_occlusion;

RASM_C_API rasm_result      RASM_CALL rasm_ambient_occlusion_init(rasm_ambient_occlusion* occlusion, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_set_camera_ambient_occlusion(rasm_renderer* renderer, rasm_camera camera, const rasm_ambient_occlusion* occlusion);
RASM_C_API rasm_result      RASM_CALL rasm_get_camera_ambient_occlusion(rasm_renderer* renderer, rasm_camera camera, rasm_ambient_occlusion* occlusion);
RASM_C_API rasm_result      RASM_CALL rasm_render_graph_add_occluded_scene_passes(rasm_render_graph* graph, rasm_scene scene, rasm_camera camera, rasm_render_target target, const rasm_shadow* shadows, uint32_t shadow_count, const rasm_render_target* sampled, uint32_t sampled_count);

/* Auto exposure (both libraries): the camera finds its exposure from the image of its first tone-mapped view, for all its
 * views, and follows over time. rasm_set_camera_exposure still counts, on top of what it finds, and
 * rasm_get_camera_shown_exposure gives both together. rasm_set_camera_auto_exposure refuses a minimum that is not above
 * 0, a maximum below it and a negative time, and the camera keeps what it had. rasm_reset_camera_history makes it take
 * the next measurement at once. */
typedef struct rasm_auto_exposure
{
    uint32_t                        size;
    rasm_bool                       enabled;                                   /* RASM_FALSE by default */
    float                           minimum;                                   /* the limits of the factor it finds; 0.125 and 8 by default */
    float                           maximum;
    float                           brighten_seconds;                          /* after this time 63 % of the way to a brighter image is done; 1 by default, 0: at once */
    float                           darken_seconds;                            /* the same to a darker image; 0.3 by default */
} rasm_auto_exposure;

RASM_C_API rasm_result      RASM_CALL rasm_auto_exposure_init(rasm_auto_exposure* settings, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_set_camera_auto_exposure(rasm_renderer* renderer, rasm_camera camera, const rasm_auto_exposure* settings);
RASM_C_API rasm_result      RASM_CALL rasm_get_camera_auto_exposure(rasm_renderer* renderer, rasm_camera camera, rasm_auto_exposure* settings);
RASM_C_API float            RASM_CALL rasm_get_camera_shown_exposure(rasm_renderer* renderer, rasm_camera camera);

/* Root motion that turns (both libraries). rasm_set_root_motion_with_turn is rasm_set_root_motion, and the node's turn
 * about the mesh's up axis leaves the pose too. rasm_take_root_motion_with_turn gives both parts of the move since the
 * last call, in world space: position += motion, rotation = turn * rotation. rasm_take_root_motion gives the first part
 * and drops the turn. */
RASM_C_API rasm_result      RASM_CALL rasm_set_root_motion_with_turn(rasm_renderer* renderer, rasm_entity entity, int32_t node);
RASM_C_API rasm_result      RASM_CALL rasm_take_root_motion_with_turn(rasm_renderer* renderer, rasm_entity entity, rasm_dvec3* motion, rasm_quat* turn);

/* A sky like the Earth's (both libraries), made from the sun's direction in place of an image: an environment, for
 * rasm_set_scene_environment, and destroyed as one. rasm_update_sky moves the sun or changes the air; the GPU then makes
 * the sky again, at most every second frame. rasm_get_sun_color gives the color of the sunlight that reaches the altitude,
 * for a directional light along -sun_direction: white at noon, red at the horizon, black at night. A new or
 * changed sky is refused with a direction of length 0, a negative value or a ground color over 1. */
typedef struct rasm_sky
{
    uint32_t                        size;
    rasm_vec3                       sun_direction;                             /* from the ground to the sun, any length, in the environment's frame (+Y up) */
    float                           sun_intensity;                             /* the sun's light before the air takes its part; 3 by default */
    float                           altitude;                                  /* meters above the ground, where the sky is seen from; 0 by default */
    float                           haze;                                      /* dust and water in the air: 0 none, 1 a clear day (default), 10 a hazy one */
    rasm_vec3                       ground_color;                              /* linear, the ground under the horizon; 0.3 by default */
    rasm_bool                       sun_disk;                                  /* show the sun itself; RASM_TRUE by default */
} rasm_sky;

RASM_C_API rasm_result      RASM_CALL rasm_sky_init(rasm_sky* sky, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_create_sky(rasm_renderer* renderer, const rasm_sky* sky, rasm_environment* environment);
RASM_C_API rasm_result      RASM_CALL rasm_update_sky(rasm_renderer* renderer, rasm_environment environment, const rasm_sky* sky);
RASM_C_API rasm_result      RASM_CALL rasm_get_sky(rasm_renderer* renderer, rasm_environment environment, rasm_sky* sky);
RASM_C_API rasm_result      RASM_CALL rasm_get_sun_color(const rasm_sky* sky, rasm_vec3* color);

/* Fog in a scene's air (both libraries): what is far fades into the light of the sky behind it. It is densest at the base
 * height and thins out above it. Point clouds, map labels and a camera's grid do not have it, and
 * neither has a view that is orthographic, cut by clip planes or a debug view. rasm_set_scene_fog refuses a visibility
 * that is not above 0, a negative scale height or color, and a sky amount outside 0 to 1, and the scene keeps what it had. */
typedef struct rasm_scene_fog
{
    uint32_t                        size;
    rasm_bool                       enabled;                                   /* RASM_FALSE by default */
    float                           visibility;                                /* meters at the base height after which 5 % of a thing's contrast is left; 1000 by default */
    float                           scale_height;                              /* meters up after which about a third of the fog is left; 100 by default, 0: the same at every height, so it hides all of the sky */
    double                          base_height;                               /* along the up of the scene's environment; 0 by default */
    rasm_vec3                       color;                                     /* times the light in it, or without from_sky the fog's own linear color; 1 by default */
    rasm_bool                       from_sky;                                  /* lit by the scene's environment and its brightest directional light; RASM_TRUE by default */
    float                           sky_amount;                                /* 0 to 1, how much of the fog in front of the sky is drawn; 1 by default */
} rasm_scene_fog;

RASM_C_API rasm_result      RASM_CALL rasm_scene_fog_init(rasm_scene_fog* fog, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_set_scene_fog(rasm_renderer* renderer, rasm_scene scene, const rasm_scene_fog* fog);

/* Environment shadows (both libraries): the light of the environment does not reach under a roof or deep into a room. A
 * grid of cells around the camera finds how much of it each place sees, one direction a frame, so what moves changes its
 * shadow over a second. They are on where the renderer config's or the view's environment_shadows says so, and in a graph
 * of your own with RASM_SCENE_EFFECT_ENVIRONMENT_SHADOWS, and take one more scene view. rasm_set_camera_environment_shadows
 * refuses a distance that is not above 0 and a strength outside 0 to 1, and the camera keeps what it had. */
typedef struct rasm_environment_shadows
{
    uint32_t                        size;
    float                           distance;                                  /* how far around the camera they reach, in world units; 32 by default. The detail is 1/32 of it */
    float                           strength;                                  /* 0 to 1, the share of them that counts; 0.8 by default. The rest stands for the light of the lamps and the sun that walls send on */
} rasm_environment_shadows;

RASM_C_API rasm_result      RASM_CALL rasm_environment_shadows_init(rasm_environment_shadows* shadows, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_set_camera_environment_shadows(rasm_renderer* renderer, rasm_camera camera, const rasm_environment_shadows* shadows);
RASM_C_API rasm_result      RASM_CALL rasm_get_camera_environment_shadows(rasm_renderer* renderer, rasm_camera camera, rasm_environment_shadows* shadows);

/* rasm_render_graph_add_scene_passes with effects, the RASM_SCENE_EFFECT_* the view is shaded with, added together. */
#define RASM_SCENE_EFFECT_AMBIENT_OCCLUSION     1u
#define RASM_SCENE_EFFECT_ENVIRONMENT_SHADOWS   2u
RASM_C_API rasm_result      RASM_CALL rasm_render_graph_add_scene_passes_with_effects(rasm_render_graph* graph, rasm_scene scene, rasm_camera camera, rasm_render_target target, const rasm_shadow* shadows, uint32_t shadow_count, const rasm_render_target* sampled, uint32_t sampled_count, uint32_t effects);

/* The backend that runs (both libraries), never RASM_BACKEND_DEFAULT but for a renderer that is not valid. */
RASM_C_API rasm_backend     RASM_CALL rasm_get_backend(rasm_renderer* renderer);

/* How a camera's clip planes show what they cut through (both libraries): the inside of every closed mesh is filled with
 * its material's base color, unlit, under hatch lines, which differ between parts next to each other. An open mesh, and a
 * MASK or BLEND material, stay hollow. It takes one more scene view while it is enabled.
 * rasm_set_camera_section_fill refuses a negative number and an alpha above 1, and the camera keeps what it had. */
typedef struct rasm_section_fill
{
    uint32_t                        size;
    rasm_bool                       enabled;                                   /* RASM_FALSE by default */
    rasm_vec4                       hatch_color;                               /* linear; w is how much of the fill a line covers, 0 to 1; 0, 0, 0, 0.6 by default */
    float                           hatch_spacing;                             /* pixels between two lines; 10 by default, 0: a plain fill */
    float                           hatch_width;                               /* pixels; 1.25 by default */
} rasm_section_fill;

RASM_C_API rasm_result      RASM_CALL rasm_section_fill_init(rasm_section_fill* fill, uint32_t size);
RASM_C_API rasm_result      RASM_CALL rasm_set_camera_section_fill(rasm_renderer* renderer, rasm_camera camera, const rasm_section_fill* fill);
RASM_C_API rasm_result      RASM_CALL rasm_get_camera_section_fill(rasm_renderer* renderer, rasm_camera camera, rasm_section_fill* fill);

#ifdef __cplusplus
}
#endif
// NOLINTEND(readability-identifier-naming)
// clang-format on
