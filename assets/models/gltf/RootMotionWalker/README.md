# RootMotionWalker

A box figure for root motion, made by `generate.py` in this folder (`python generate.py` writes `RootMotionWalker.gltf`).
Its clip `Walk` moves the node `root` 1.2 m along +Z per 1 s loop while the legs and arms swing; `Idle` holds the root
still; `Turn` is `Walk` on a quarter of a circle, so the root also turns 90° about +Y per loop. The node `hand_R` holds the right arm. `examples/37_attachments` and the image test `attachments` use it.

Made for RASM; no third-party content. Public domain (CC0 1.0).
