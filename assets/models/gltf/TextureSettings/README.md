# TextureSettings

Quads for glTF's texture settings, made by `generate.py` in this folder (`python generate.py` writes `TextureSettings.gltf`). The image test `texture_settings` draws it.

- **Left, 3 x 3:** one image under every pair of wrap modes, u's by column and v's by row: repeat, mirrored repeat, clamp to edge.
- **Right, 2 x 3:** a 16-bit normal map of a dome as it is, turned by 60 degrees (on a quad with the normals of a round surface) and mirrored (`KHR_texture_transform`). The left quad of each pair has tangents, the right one has none. Both must look the same.

Made for RASM; no third-party content. Public domain (CC0 1.0).
