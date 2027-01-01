## PKZLib
[![Ask DeepWiki](https://deepwiki.com/badge.svg)](https://deepwiki.com/goliathret/PKZLib)
[![Discord Server](https://img.shields.io/badge/-Join%20Server-5865F2?logo=discord&logoColor=white)](https://discord.gg/Pv4STSn6d9)
[![Releases](https://img.shields.io/github/v/release/goliathret/pkzlib)](https://github.com/goliathret/pkzlib/releases)


PKZLib is a C++ library, which aims to recreate parts of the Goliath Engine, created by Beenox, so they can be usable in modern projects, with the main goal being *accurate reading/writing for the engine's proprietary formats*.
This includes chunk handling, and a *Package Manager* for multiple package files at once.

## BaseUtils
BaseUtils is what powers the Goliath Engine's math, logic, and any algorithms implemented in the games. PKZLib contains accurate recreations of the BaseUtils system.

## Building

Header-only C++17, except the code for textures and pictures, which builds into the
`pkzlib_textures` library on the `thirdparty/textures` submodules (ReXGlue, libsquish, stb). zlib (`contrib/zlib`)
is needed for the `.pkz` container.

```
git submodule update --init
cmake -S . -B out -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out
out/pkzlib_selftest
```

Consumers link the `pkzlib` INTERFACE target.

## Packages and chunks

A package is a tree of chunks. `insert` puts one into a package or into another chunk, and `last` is the one that was
put in last, so the next one can go into that:

```cpp
#include "Package/PKChunkBuilders.h"
using namespace PKChunkBuilders;

PKPackage game = PKPackage();
game.ReadFromFile("BaseGameplay.pkz");

PKPackage pak = PKPackage();
pak.insert(PackageRoot(900, "MyPackage"));
Library(pak, Gen_TextureLibrary).insert(Take(game, kCMResourceType_Texture, "SM99_Spiderman_D"));
Library(pak, Gen_TextureLibrary).insert(RZTexture::FromFile("MyPicture_D.png").Build());
Library(pak, Gen_BinaryDataLibrary).insert(RZBinaryData::FromFile("my_folder", "notes.txt").Build());

Link(pak);
pak.WriteToFile("my_package.pkz", true);
```

| Function | What it does |
| --- | --- |
| `PackageRoot` | the first chunk, with the header and the libraries that every package of the game has |
| `Library` | the library for a kind of resource. One that is not there yet gets the place that it has in the game |
| `Take` | gives a resource of a package as one chunk, with its data inside |
| `Build` of `RZTexture`, `RZAnimEdit` and `RZBinaryData` | the same for a new one, from a picture, an animation or any other file |
| `CMChunk::WriteToFile`, `ReadFromFile` | keep a chunk in a file |
| `Link` | the last step before a package is written: it puts the data where the engine looks for it |

So the package looks like one of the game, also in [PKZ GUI](https://github.com/Graine25/pkzgui). A package that was read
can get more resources in the same way:

```cpp
Library(game, Gen_TextureLibrary).insert(Take(other, kCMResourceType_Texture, "SM99_Spiderman_D"));
Link(game);
```

## Animations

`Resource/RZHAnim.h` plays the skeletal animations (HAnim) of a package. `Resource/RZAnimEdit.h` changes them and
writes them back: keep some bones, put bones of another clip on, turn the whole body, cut out a part. It holds all
that a package has about a clip, with its events, references, bounds and morphs. `Resource/RZAnimScene.h` turns a
clip into glTF, which Blender and others edit, and back.

`pkzanim` does the same from the command line. `bone+` is a bone with all below it:

```sh
pkzanim list BaseHero.pkz Web_Air                       # clips, with their CRCs
pkzanim bones BaseGameplay.pkz                          # the skeleton
pkzanim export BaseAmazing.pkz 0x70339264 swing.glb     # and swing.anim.json: events, morphs, which bones
pkzanim edit swing.glb shot.glb --keep "Bone_Shoulder_L+" --name My_Shot
pkzanim import shot.pkz 900 shot.glb
```

`--body BaseGameplay.pkz "SpiderManAmazing[Hi]"` puts a model into the exported file, only for the eyes.

```cpp
RZAnimScene shot = RZAnimScene::Load("shot.glb");
shot.clip.Cut(0, .2f);
RZAnimEdit::BuildPackage({shot.clip}, 900).WriteToFile("shot.pkz");
```

In a blend tree of the engine, bones without a track show what is played below. So a clip of one arm goes over
any pose of the body.

### Cutscenes

`RZCutscene::Load` reads a cutscene: who is in it, the sounds, and the animation of each actor, also of the camera.
`pkzanim export` turns that of a character or a thing into glTF.
`Resource/RZCutsceneEdit.h` makes a new one, and `Resource/RZCameraPath.h` the animation of its camera from a few keys:

```cpp
RZCameraPath path;
path.keys = {{0, {0, 2, -6}, {0, 1, 0}, 60}, {5, {0, 2, -3}, {0, 1, 0}, 40}}; // time, place, target, angle

RZCutsceneEdit scene;
scene.name = "MyScene";
scene.length = 5;
scene.actors.push_back({RZCameraPath::Object(), path.Build("MyScene#Camera", scene.length)});

for (const CMChunk& animation : scene.BuildAnimations())
    Library(package, Gen_HAnimLibrary).insert(animation);
Library(package, Gen_CutSceneLibrary).insert(scene.Build());
```

An object of the class `CutscenePlayer` plays it in the game.

## Models

`pkzmodel` copies a model of a package into a new package, under a new name, with the materials, textures and skeleton
that it needs. What a `--parent` has is left out, as the game loads that one anyway:

```sh
pkzmodel list BaseGameplay.pkz SpiderMan
pkzmodel copy BaseGameplay.pkz SpiderManAmazingScarlet --as MySuit --parent BaseGameplay.pkz my_suit.pkz
```

`Resource/RZModelCopy.h` does the same in C++.

`pkzrip` takes models apart into files that other programs edit, and builds a package from them again:

```sh
pkzrip rip BaseGameplay.pkz suits --skeleton SpiderManAmazing SpiderManAmazing SpiderMan2099
pkzrip build suits my_suits.pkz
```

| File | What it is |
| --- | --- |
| `<model>/<model>.glb` | mesh, bones, weights, UV maps and shapes, for Blender and others |
| `<model>/<surface>.chunk` | a surface, with its values, the names of its textures and its shader containers |
| `<model>/model.chunk`, `mesh.chunk` | the rest of the model, and its mesh as the package had it |
| `textures/<texture>.dds`, `.chunk` | the picture with its mipmaps, and how the engine stores it |
| `skeleton.chunk` | the bones that the models hang on |

A `.chunk` is a part of the package just as it stands there. What nobody edited is built from it, byte for byte. An
edited `.glb` or `.dds` is packed anew: `build` cuts the mesh into parts of at most 59 bones, joins the triangles into
strips and names every mesh and picture that is no longer as it was. `rip` leaves files that are there as they are, so
delete one to get the original back. Models with several levels of detail are not supported. Those are mostly objects of
the levels.

In C++, `Resource/RZModelFiles.h` has `Rip` and `Build`. `LoadTextures` and `LoadModels` give the files as chunks, for a
package that you put together yourself. `Resource/RZModelScene.h` turns one model into glTF and back.

## Making packages

`pkztool make` turns a text file, the manifest, into a package. It needs no other program: it scales and compresses
the pictures, lays out sheets and copies parts of other packages.

```sh
pkztool make icons.manifest icons.pkz --paks path/to/Data
```

One entry per line, `#` begins a comment. Files are looked for beside the manifest and then below `--paks`, and
`.pak` also finds `.pkz`. `--paks` can be there more than once.

```
package 0x7EA Icons                      # number and name
languages 1 2 5 3 4
compress true

strings menu.txt Menu lang=0x11          # NAME<TAB>text; the bits say which languages have it
strings menu.fr.txt Menu lang=0x2 base=menu.txt       # what the file leaves out comes from base
strings own.txt Texts achievements=achievements.toml prefix=ACH_   # a list that ReXGlue writes, then own.txt

texture Logo png logo.png                # RGBA
texture Wall png wall.png dxt1 mips=5 size=1024x1024
texture Wall_N png wall_normal.png normal bump=0.4 mips=5          # from a usual normal map
texture Wall_S png wall_shine.png dxt1 linear                      # data, not a colour
texture Font dds font.dds nomips         # blocks as they are; also linear, normal and bump=
texture Icons atlas 8 48 icons cell=64 last=secret.png             # 8 columns, icons/1.png and so on
texture Key key up.png down.png 1024 256 16 240 dxt5               # two states in one texture
texture Arrow from Main.pkz Menu_Arrow   # copies one

buttons Sheet Cells IC_ buttons.txt art dxt5   # a sheet of buttons, see tools/pkztool_buttons.h
font Title from Main.pkz TempusGothic atlas=Font
textstyle Body from Main.pkz TCRWindow_Body
window Card type=1 rect=0.25,0.25,0.5,0.5 texture=Logo
windowgrid Row 1 6 step=0,0.15 type=0 parent=Card   # Row00 to Row05
```

For redrawn suits, `shine` learns from original suits how their colours shine, and `suit` makes all three textures of
a suit from a colour picture and a normal map. The ear, which the art does not have, comes from the original:

```
shine BaseGameplay.pkz SMA_SMAmazingState00 SMA_SMAmazingState03
suit Redrawn_State00 BaseGameplay.pkz SMA_SMAmazingState00 diffuse.png normal.png mips=5
texture Redrawn_S dimred BaseGameplay.pkz SM99_Spiderman_S[Hi] diffuse.png gain=0.5 dxt1 linear
```

## Mods for EdgeOfTimeRecomp's 2.0 update

EdgeOfTimeRecomp's 2.0 update takes mods as a folder with a `mod.toml` and a `.pkz`. The `.pkz` is a package like those of
the game, with `reeot_pack` as the third argument of `PackageRoot`:

| Part of a mod | Library | Made with |
| --- | --- | --- |
| pictures | `Gen_TextureLibrary` | `RZTexture::FromFile` |
| models and their bones | `Gen_GeometryLibrary`, `Gen_HierarchyLibrary` | `RZModelFiles`, or `Take` |
| animations | `Gen_HAnimLibrary`, `Gen_AnimCueLibrary` | `RZAnimScene` and `RZAnimEdit` |
| cutscenes | `Gen_CutSceneLibrary` | `RZCutscene`, `RZCutsceneEdit` and `RZCameraPath` |
| code, shaders and everything else | `Gen_BinaryDataLibrary` | `RZBinaryData::FromFile` |

Two mods with their source: [Web Hang](https://github.com/goliathret/reeot-webhang), which has animations of its own, and
[Beyond](https://github.com/goliathret/reeot-beyond), which has models, textures and a shader.

## Title and platform layouts

Binary layout definitions live in `Formats/<title>/<platform>.h`, such as
`Formats/EOT/Xbox360.h` and `Formats/TASM2/PC.h`. Keep offsets, record sizes,
and chunk versions in the corresponding header. Shared layout structs belong
in `Formats/`. Readers in `Package/`, `Resource/`, and `Geo/` can use the
same struct to decode compatible layouts. Select the layout from the relevant
chunk ID, version, and byte order. Use title metadata when those fields are
ambiguous. Keep typed chunk reads so the compiler's struct layout cannot affect
the on-disk format.

| Title directory | Platform coverage planned |
| --- | --- |
| `SD` | Wii, Xbox 360, PS3, PC |
| `EOT` | Wii, Xbox 360, PS3 |
| `TASM` | Wii, Xbox 360, PS3, PC, Wii U, Vita |
| `TASM2` | Xbox 360, Wii U, PC, PS3, PS4, Xbox One |

Add a platform header when a verified layout needs it. This table tracks the
intended coverage of the repository.

## Schema-driven field dumps (Heavy beta)

`tools/pkzfields.py` walks a raw `.pak` chunk tree and decodes leaf payloads
with composable XML schemas. Engine-wide layouts live in
`schemas/goliath.xml`. Title-specific fields for the dump tools live in the
corresponding XML schema.

```sh
# Decode common package/resource fields.
python tools/pkzfields.py game.pak --chunk GenSub_ResourceHeader

# Add Spider-Man: Edge of Time layouts and inspect its world draw table.
python tools/pkzfields.py level.pak --game eot \
  --chunk RenderOctree_Prims --max-records 8

# Machine-readable output for corpus analysis.
python tools/pkzfields.py game.pak --game eot --json > fields.json
```
