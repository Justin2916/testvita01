Compiled GXM shaders the VPK carries (`app0:shaders`), so players need no shader compiler of their own.

They come from a console: the game compiles each Cg shader (`source/platform/vita/shaders`) with the console's
`libshacccg.suprx` the first time it runs, and keeps it as `ux0:data/vitawind/shaders/<name>-<hash>.gxp`. Copy those
files here. `<hash>` is the source's, so a shader changed since is compiled again on the console (and its old file here
is ignored) until its new one is copied in.

`tools/vita/shaders.py` finds those missing here and fetches them (VITA.md, Shaders).
