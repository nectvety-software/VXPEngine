# VXPEngine / VXPGDX — SKILLS

Tài liệu recipe cho AI agent làm việc với lõi mới. `PROMPT.md` là operating contract; file này là cookbook thực thi.

## Skill 1 — Khảo sát core trước khi sửa

```text
1. git status --short
2. đọc public header
3. tìm implementation
4. tìm sample đang dùng API
5. tìm regression test
6. xác định package/export path
```

Ưu tiên `engine/coremre/include/vxpgdx/`, `graphics/`, `physics/`, `engine/coremre/tests/`, `docs/VXPGDX.md`, `examples/MiniFarmDemo/`.

## Skill 2 — Tạo sample từ asset folder

1. Liệt kê asset + kích thước.
2. Xác định tile/frame/UI.
3. Giữ nguyên source asset.
4. Copy runtime subset nếu sample cần self-contained.
5. Viết `tools/generate_assets.py` deterministic.
6. Sinh VXA8 + atlas JSON.
7. Pack VXAT + VXTM v3.
8. Code gameplay bằng VXPGDX.
9. Build ARM.
10. Chạy VXPEmu và test interaction.

Reference: `examples/MiniFarmDemo/`.

## Skill 3 — TextureAtlas/VXA8

```cpp
AssetManager<2> assets;
assets.configure(loadFn, freeFn);
assets.loadTexture("game.vxa8");
Texture* texture = assets.getTexture("game.vxa8");

TextureAtlas<96> atlas;
atlas.loadVxat(*texture, vxatBytes, vxatSize);
const AtlasRegion* hero = atlas.findRegion("hero_idle");
```

Pack metadata:

```bat
python tools\vxpgdx_pack_atlas.py atlas.json game.vxat
```

Lookup tên ở setup; giữ pointer/index cho hot loop nếu cần.

## Skill 4 — TiledMap/VXTM v3

```cpp
TiledMap<4,4,2,64,16> map;
map.loadVxtm(data, size);

OrthographicCamera camera(240,320);
TiledMapRenderer<96> renderer;
renderer.setView(camera);
renderer.setMaxTilesPerFrame(360);

batch.begin(fb,240,320);
renderer.render(map,atlas,batch);
batch.end();
```

Collision query:

```cpp
if (map.cellHasFlags(0, tx, ty, TileFlagSolid)) {
    // blocked
}
```

Animation: `renderer.setAnimationTime(gameTimeMs);`.

VXTM v3 bits: H=`0x8000`, V=`0x4000`, D=`0x2000`, GID=`0x1FFF`, empty=`0xFFFF`.

## Skill 5 — Camera + culling

```cpp
int cx = clamp(playerX - 120, 0, worldW - 240);
int cy = clamp(playerY - 160, 0, worldH - 320);
camera.setPositionQ8(cx << 8, cy << 8);
renderer.setView(camera);
```

Không render toàn map; dùng TiledMapRenderer camera culling.

## Skill 6 — SpriteBatch

```cpp
batch.draw(region, x, y, w, h, tint, alpha, VXPE_BLEND_ALPHA,
           flipX, flipY, z, flipDiagonal);
```

Dùng atlas/source rect thay vì texture riêng từng frame. Batch tự auto-flush.

## Skill 7 — Animation

```cpp
VxpeRectI frames[5];
Animation walk(texture, frames, 5, 120, true, false);
walk.update(deltaMs);
TextureRegion frame = walk.getKeyFrame();
```

Time-based, không frame-count-based.

## Skill 8 — Scene2D HUD/UI

```cpp
using namespace vxpe::gdx::scene2d;
using namespace vxpe::gdx::scene2d::ui;

Stage stage(240,320);
Panel hud;
Label title("FARM");
hud.addActor(title);
stage.addActor(hud);
```

Frame:

```cpp
stage.act(deltaSeconds);
stage.draw(framebuffer,240,320);
```

Input:

```cpp
stage.touchDown(x,y,0,0);
stage.touchDragged(x,y,0);
stage.touchUp(x,y,0,0);
```

Actor lifetime phải ổn định vì Group/Stage giữ non-owning pointers.

## Skill 9 — ScrollPane + List

```cpp
List<16> list;
list.addItem("A");
list.addItem("B");

ScrollPane pane;
pane.setBounds(8,27,188,180);
pane.setWidget(list);
```

ARM-friendly:

```cpp
pane.setScrollPixels(0,y);
int maxY = pane.getMaxScrollYPixels();
```

Test đúng phải có content > viewport, tap callback, drag scroll, không click nhầm và thấy bottom items.
MRE pen path phải forward `TAP → touchDown`, `MOVE → touchDragged`, `RELEASE/ABORT → touchUp`.
Phía emulator, `EmulatorWidget` phải emit mã MRE (`VM_PEN_EVENT_TAP/MOVE/RELEASE`,
1/3/2) chứ không phải action Qt — xem Skill 37.

## Skill 10 — Particle VFX

```cpp
VxpeParticlePool pool;
vxpe_particles_init(&pool, VXPE_PARTICLE_POOL_MAX);

VxpeParticleSpawn p{};
p.x=x; p.y=y;
p.vx_q8=vx; p.vy_q8=vy; p.ay_q8=gravity;
p.lifetime_ms=400;
p.color565=0xFFFF; p.tint565=tint;
p.alpha_start=220; p.alpha_end=0;
p.size_start=2; p.size_end=1;
p.blend=VXPE_BLEND_ALPHA;
vxpe_particles_spawn(&pool,&p);
```

Frame: `vxpe_particles_update` + `vxpe_particles_draw`.

## Skill 11 — Particle physics

```cpp
VxpeParticlePhysicsWorld world{};
world.bounds_enabled=1;
world.bounds_response=VXPE_PARTICLE_COLLISION_BOUNCE;
world.colliders=colliders;
world.collider_count=count;

VxpeParticleCollisionEvent events[8];
vxpe_particles_update_physics(&pool,deltaMs,&world,events,8);
```

Responses: NONE / BOUNCE / STOP / KILL.

## Skill 12 — Tile collision nhẹ

```cpp
int tx = worldX / tileW;
int ty = worldY / tileH;
bool blocked = map.cellHasFlags(layer,tx,ty,TileFlagSolid);
```

Với mutable map, copy cell layer vào caller-owned RAM rồi trỏ `layer.cells` sang buffer đó.

## Skill 13 — Full physics

Headers:

```cpp
#include "physics/CollisionSystem.h"
#include "physics/KinematicActor.h"
#include "physics/RigidActor.h"
#include "physics/PhysicsScheduler.h"
```

Character dùng `KinematicActor::moveAndSlide` / `moveAndCollide`.
Dynamic body dùng `RigidActor`.
World dùng `PhysicsScheduler` fixed timestep.
Dùng SpatialGrid/query cho area lookup và `TileCollisionBuilder` khi behavior layer cần body/sensor.

## Skill 14 — Rich 2D/2.5D

Lower-level modules khi facade chưa đủ:

```text
graphics/VxpRender2D.h
graphics/VxpSpriteFx.h
graphics/VxpLight2D.h
graphics/VxpCinematic2D.h
graphics/VxpVfx2D.h
```

Techniques: parallax, radial light, additive glow, multiply shade, camera shake, perspective floor, sprite-scale depth, particle trail.

## Skill 15 — Tối ưu ARM

Checklist:

```text
[ ] không allocation trong frame
[ ] fixed-capacity
[ ] camera culling
[ ] visible-row culling
[ ] cached layout/preferred size
[ ] integer UI hot path
[ ] atlas/batching
[ ] dense particle active list
[ ] 30 FPS khi phù hợp
```

Compile:

```bat
arm-none-eabi-g++ -std=c++17 -Os -fno-exceptions -fno-rtti ^
  -ffunction-sections -fdata-sections ...
```

Inspect: `arm-none-eabi-nm -u object.o`; chú ý `__aeabi_fmul` / `__aeabi_fdiv`.

## Skill 16 — Regression VXTM/UI

```bat
cmake -S engine\coremre\tests -B engine\coremre\build-vxpgdx-tests -G "MinGW Makefiles"
cmake --build engine\coremre\build-vxpgdx-tests
ctest --test-dir engine\coremre\build-vxpgdx-tests --output-on-failure
```

Tests cover v1/v2 compatibility, v3, H/V/D, flags, animation, objects, malformed input, packer, GID boundary và UI.

## Skill 17 — Build ARM sample

```bat
examples\MiniFarmDemo\build_arm.bat
```

Artifact: `examples/MiniFarmDemo/build-arm/main/mini_farm_demo.vxp`.

Newlib `_read/_write/_close/_isatty` warnings có thể là syscall stubs đã biết; phân biệt warning với link failure thật.

## Skill 18 — Chạy VXPEmu

```bat
examples\MiniFarmDemo\run_vxpemu.bat
```

Test tối thiểu: launch, render, movement, collision, animation, VFX, UI open/close, list selection, scroll/touch nếu có, app remains responsive.

Nếu screenshot/input automation nhắm nhầm browser/Explorer thì test INVALID.

Chạy lặp lại được bằng core headless (không cần GUI, không cần desktop focus):

```bat
D:\MRE\VXPEmu\build-new\VXPTest.exe ^
  %CD%\examples\Surface2DLab\build-arm\main\surface2d_lab.vxp 8 tmp\run tmp\frames.script
```

Đường dẫn `.vxp` phải tuyệt đối: bản tương đối load fail với
`VXP file format not recognized` nhưng `loadError` vẫn rỗng, chỉ `frames=0` và
console tail trong `report.txt` mới lộ ra.

`report.txt` phải có `frames > 0`, `loadError` rỗng, `state != Error`. Exit code
`0` chỉ nói state cuối là `Running`/`Stopped`; nó không chứng minh có frame nào
được vẽ, nên vẫn phải đọc `frames`. Chi tiết script: Skill 37.

## Skill 19 — Package core

```bat
.venv\Scripts\python.exe tools\pack_core.py
.venv\Scripts\python.exe tools\verify_core.py packaging\coremre\2.0.0
```

Đảm bảo public headers/tools/tests mới được ship.

## Skill 20 — Thêm API kiểu LibGDX

1. Xác định LibGDX analog về ergonomics.
2. Rút gọn cho QVGA/MRE.
3. Fixed-capacity.
4. Ownership đơn giản.
5. Không yêu cầu exception/RTTI.
6. Host regression.
7. ARM compile.
8. Sample sử dụng thật.
9. Docs.
10. Package export.

Không copy nguyên API desktop nếu gây heap pressure hoặc giả định GPU hiện đại.

## Skill 21 — Debug runtime “không thấy gì”

```text
1. .vxp có được tạo?
2. resource pack có asset?
3. vm_load_resource size > 0?
4. framebuffer/layer tạo được?
5. screen size đúng?
6. timer/update chạy?
7. VXPEmu Responding?
8. screenshot đúng cửa sổ?
```

## Skill 22 — Backward compatibility

- Giữ VXTM v1/v2 loader.
- Zero-init public operation structs.
- Test old sample khi đổi renderer.
- Không đổi enum/bit layout tùy tiện.
- Breaking change phải có version mới.

## Skill 23 — MiniFarmDemo testbed

`examples/MiniFarmDemo` đang exercise AssetManager, TextureAtlas, VXTM v3, TiledMapRenderer, camera, SpriteBatch, Animation, tile flags, mutable cells, particle pool, Stage/Panel/Label và ScrollPane/List.

Tính năng mới nên có use case nhỏ tại đây nếu phù hợp: weather, day/night, NPC pathfinding, save/load, animated crops, triggers, camera shake hoặc dialog.

## Skill 24 — Completion checklist

```text
[ ] source-of-truth đúng
[ ] không đụng thay đổi không liên quan
[ ] host compile/regression
[ ] ARM build
[ ] sample .vxp
[ ] VXPEmu nếu runtime task
[ ] behavior đã quan sát
[ ] docs cập nhật
[ ] package verify nếu public core
[ ] chưa commit/push nếu chưa được yêu cầu
```

Báo cáo rõ phần nào PASS và phần nào chưa kiểm chứng.

## Skill 25 — Tái tạo đồ họa từ video bằng VxpScene25D

Dùng khi video tham chiếu có phối cảnh, vật thể scale theo khoảng cách, fog, light hoặc rope/beam mà tilemap 2D không đủ.

### Phân tích video

Tách keyframe ở đầu/giữa/cuối và ghi lại:

```text
camera horizon
perspective plane(s)
billboard objects
foreground occluders
lights / glow
fog / palette tint
rope / fishing line / cable
shadow
particles / splash
UI
```

Không cần true 3D nếu scene có thể biểu diễn bằng textured plane + billboard.

### Runtime recipe

```cpp
#include "graphics/VxpScene25D.h"

VxpeCamera25D cam{};
vxpe25d_camera_init(&cam, 240, 320, 80, 160);
cam.world_y = 64;

VxpePlane25D pool{};
pool.center_x = 120;
pool.top_y = 82;
pool.bottom_y = 248;
pool.top_width = 120;
pool.bottom_width = 330;
pool.ripple_amplitude = 1;
vxpe25d_draw_plane(fb, 240, 320, &waterSprite, &pool);

VxpeBillboard25D object{};
object.world_x = x;
object.world_y = y;
object.world_z = z;
object.world_w = 24;
object.world_h = 24;
object.pivot_x_q8 = 128;
object.pivot_y_q8 = 256;
vxpe25d_draw_billboard(fb, 240, 320, &sprite, &cam, &object);
```

Sau world draw:

```cpp
vxpe25d_draw_ground_shadow(...);
vxpe25d_draw_rope_world(...);
vxpe2d_lightmap_composite_add(...);
vxpe25d_apply_grade(...);
```

### Editor Assets recipe

Chọn một loại:

```text
2.5D / Billboard
2.5D / Perspective Plane
2.5D / Water Surface
```

Mở tab **2.5D**. Với scene kiểu The Water Museum, chọn preset **Water Museum / Green Pool** rồi tinh chỉnh:

- pivot;
- world width/height;
- fog near/far/strength/color;
- plane top/bottom width;
- plane top/bottom Y;
- ripple amplitude;
- shadow radius/alpha;
- grade tint/vignette/dither.

Khi lưu, kiểm tra `*.asset.dtfe` có block `scene25d`; mở lại asset phải restore đúng các giá trị.

### Performance

- perspective plane render scanline, không polygon mesh;
- 1–2 plane lớn mỗi frame là mục tiêu;
- billboard dùng fixed-point projection;
- không heap allocation trong render;
- grade là full-frame pass: chỉ bật khi visual gain đáng giá;
- fog/light có thể render quarter-resolution bằng `VxpLight2D`;
- ưu tiên 30 FPS trên QVGA.

### Regression gate

Chạy `vxpe_scene25d_runtime` trong `engine/coremre/tests`, ARM cross-compile module và test Editor Assets bằng `py_compile` + save/reload metadata.

## Skill 26 — Ký VXP an toàn, không commit khóa

Luồng chuẩn:

```text
project (CERTID=1, CERT=none)
       ↓
Build ARM base VXP
       ↓
%LOCALAPPDATA%/VXPEngine/signing/apps/<appid>-<vendor>/private.pem
       ↓
vxp_signer.py
       ↓
<app>-signed.vxp (certid 100)
```

Quy tắc:

1. Dùng `signing_service.ensure_signing_identity(project)`; không tự copy key vào project.
2. Nếu gặp identity legacy trong source tree, giữ identity canonical cũ hơn/đã dùng và di chuyển bản legacy ra AppData. Nếu hai key khác nhau, không xóa bừa; lưu conflict ngoài Git.
3. `Build ARM` là unsigned cho dev/VXPEmu; dùng `Build ARM Signed` cho artifact ký.
4. Signer phải in `VERIFY : OK`, đúng App ID/vendor và `CERT ID : 100`.
5. Project `.gitignore` và repo `.gitignore` phải chặn private-key formats.
6. Trước commit/push: kiểm tra `git status --short`, xác nhận không có `signing/` hay private-key file được stage/tracked; không commit `.vxp`, `.sha256` build output nếu không phải release workflow riêng.
7. Không log hoặc trả về nội dung private key; fingerprint/public key metadata thì được.

## Skill 27 — Stage2D kiểu Saturn/Neo Geo từ video

Dùng khi video có camera ngang và background nhiều lớp nhưng không cần perspective 2.5D.

Pipeline:
```text
video keyframes
  -> sky
  -> slow parallax cliff/background
  -> raster water/cloud band
  -> ground/foreground
  -> fighter sprites
  -> splash/impact particles
  -> HUD
```

Core recipe:
```cpp
#include "graphics/VxpStage2D.h"
VxpeStageCamera2D cam{};
vxpe_stage_camera_init(&cam, 240, 480);
vxpe_stage_camera_follow(&cam, fighter_world_x, 64);

VxpeStageBand2D water{};
water.dst_y = 92;
water.dst_h = 126;
water.parallax_q8 = 90;
water.repeat_x = 1;
water.raster_wave = 1;
water.wave_amplitude = 3;
water.wave_shift = 2;
water.wave_phase = frame & 15;
vxpe_stage_draw_band565(fb, 240, 320, &waterTexture, &cam, &water);
```

Editor Assets:
- `Stage2D / Parallax Layer`
- `Stage2D / Water Band`
- `Stage2D / Ground`
- `Stage2D / Foreground`

Preset `Retro Beach Fighter / Saturn` starts at ~35% water parallax, scanline wave amplitude 3, Y around 92 and a full-width repeat. Save/reload must preserve the `stage2d` metadata block.

Performance rules:
- 3-5 stage bands maximum on QVGA;
- raster-wave only where it creates visible motion;
- use RGB565 nearest-neighbour;
- reuse ParticlePool for splash/impact;
- camera and scrolling remain integer/fixed-point;
- target 30 FPS on ARM/VXPEmu.

## Skill 28 — Nhập resource từ các project MRE cũ

Dùng cho project có cấu trúc kiểu:
```text
game/
  res/
    bg1.png
    hero1.gif
    hero1.ani
    boss1.gif
    boss1.ani
    fire.gif
    coin0.png
    menu_bg.gif
    stage.map
    theme.mid
```

Trong Editor Assets chọn **Nhập res cũ** (`Ctrl+Alt+R`) và chọn thư mục `res/`.

Importer:
1. quét recursive;
2. phân loại background/character/enemy/boss/effect/item/ui/audio/map;
3. giữ unknown trong `assets/legacy/misc`;
4. giữ binary descriptor nguyên byte;
5. nếu `.ani/.vpea/.jmp/.jop` cùng basename với image thì đặt descriptor cạnh image và ghi `paired_asset` trong catalog;
6. xử lý collision bằng tên suffix thay vì ghi đè file khác nội dung;
7. không ghi absolute source path vào catalog.

Regression bắt buộc:
```text
python reports/harness_legacy_asset_import.py
```

Với corpus thực `Transform Robots`, smoke target hiện tại là 138 files và pairing `boss1_1.ani -> assets/scenes/bosses/boss1_1.gif` phải giữ nguyên byte.

## Skill 29 — Legacy Asset Browser / metadata editor

Trong Editor Assets mở tab **Legacy** sau khi dùng `Nhập res cũ`.

Browser hỗ trợ:
- thumbnail grid;
- filter category;
- search theo filename/role/tag/note;
- large preview;
- paired preview cho descriptor binary;
- chỉnh `category`, `display_name`, `role`, `tags`, `notes`;
- double-click để mở ảnh/paired asset lên canvas.

Metadata được ghi vào `assets/legacy/legacy_assets.catalog.json`; không sửa bytes của `.ani/.vpea/.jmp/.jop`.

Regression:
```text
python reports/harness_legacy_asset_editor.py
```

Real-corpus smoke với Transform Robots phải giữ:
```text
138 assets total
boss category = 8
boss1_1.ani preview -> boss1_1.gif
```

## Skill 30 — Strategy RPG UI 240x320

Header:
```cpp
#include "vxpgdx/StrategyRPG.h"
```

Core primitives:
- `NinePatch` — scalable ornate frames/buttons from one atlas region;
- `ScreenStack` — fixed-capacity screen/navigation stack with simple transitions;
- `LocalizationTable` — fixed multilingual lookup with English fallback;
- `StrategyGrid` — battle-grid cursor plus move/attack/skill overlays;
- `WorldMap` — stage nodes with Locked/Open/Cleared state and up to 3 stars;
- `drawSoftkeyBar`, `drawDialogueBox`, `drawResultPanel` — QVGA UI helpers.

Recommended composition:
```text
TextureAtlas -> medieval skin/portraits/icons/units
TiledMap     -> town/battle/world backgrounds
Scene2DUI    -> menus, lists, settings, build/army panels
StrategyRPG  -> skin, navigation, localization, battle/world/dialog/result
```

Regression:
```text
vxpgdx_strategy_rpg_regression
```

## Skill 31 ? Multi-style game graphics

Use graphics/VxpArtStyle.h. Profiles include Pixel Classic/Modern, Cozy Farm, Dark Fantasy, Neon Action, Pastel Platformer, Retro Handheld, Cel-Shaded Cartoon, Saturated Adventure, Strategy RPG, Painterly Fantasy and Low-Poly 2.5D. For jungle/cartoon traversal references prefer VXPE_ARTSTYLE_SATURATED_ADVENTURE with teal depth fog, warm light and cyan movement trails.

## Skill 32 — Retro 2.5D / 3D tối ưu MRE

Dùng cho game 240x320 phong cách low-poly cuối 1990s, mall liminal, aquarium, phiêu lưu góc nhìn phối cảnh.

### Chọn renderer

- Billboard + perspective plane (`VxpScene25D`) nếu camera chủ yếu cuộn và thứ tự vẽ biết trước.
- `VxpToon3D` khi cần yaw/pitch, depth occlusion theo pixel, hoặc mesh góc cạnh có ánh sáng mặt.
- Bắt đầu ở 120x160: RGB565 color + depth tốn 76.8 KB; upscale world, sau đó vẽ HUD/text ở 240x320.

### Asset và chuyển động

- Dùng mesh ít polygon, texture RGB565 nhỏ (ví dụ 8x8/16x16), nearest-neighbour và UV wrap.
- Bake ánh sáng vào màu/material theo mặt; dùng depth fog để phân tách lớp.
- Tạo texture từ source qua script deterministic; source chất lượng cao không bắt buộc đóng gói vào VXP.
- Nước/đài phun dùng phase UV hoặc vài sprite frame; cá dùng billboard với LUT. Camera drift tính từ elapsed milliseconds.
- Không decode texture, tạo heap hoặc dựng geometry trong frame loop.

### Tối ưu và kiểm chứng

- Giữ edge stepping và quotient/remainder barycentric stepping trong rasterizer ARM.
- Nếu pass sky/gradient sẽ phủ cả màn hình, dùng `vxpe_toon3d_clear_depth` để tránh ghi màu thừa; geometry ngoài viewport được coarse-reject theo bounding box.
- Texture perspective-correct vẫn là mặc định; affine depth chỉ dùng cho mặt phẳng phẳng, không texture/fog/Gouraud và không gần nhau theo depth.
- Regression: `vxpe_toon3d_runtime`, `vxpe_toon3d_c_api`, `vxpe_scene25d_runtime`.
- So sánh ảnh exact-depth trước/sau bằng host build với `VXPE_TOON3D_STEPPED_RECIPROCAL`, rồi cross-compile `VxpToon3D.cpp` ARMv5TE.
- Xem `docs/CORE_25D_3D_RENDERING.md` và `reports/graphics-benchmark/README.md`; host timings chỉ là so sánh tương đối, không phải FPS máy.

## Skill 33 — Super Scaler pseudo-3D racing

Dùng cho game đua xe arcade góc nhìn sau xe trên màn hình dọc 240×320.

- Ưu tiên `graphics/VxpSuperScaler.h` cho road scanline RGB565: road hẹp ở chân trời, mở rộng về camera, bend Q8, curb luân phiên và lane marker đứt đoạn.
- Renderer không cấp phát heap; dùng LUT depth và span fill. Giữ state actor cố định, cập nhật phase theo tốc độ, không tính float hoặc chia trong vòng lặp pixel.
- Vẽ background/horizon trước, road tiếp theo, rồi roadside objects và traffic từ xa đến gần; scale sprite theo depth và cull ngoài viewport.
- Cho người chơi điều khiển rõ ràng: steer, accelerate, brake/boost, pause. Dùng hình gốc, không tái sử dụng logo/xe/asset có bản quyền.
- Build host regression và ARMv5TE; chỉ công bố FPS sau khi đo trên thiết bị thật. Xem `docs/SUPERSCALER_ROAD.md` và `examples/SuperScalerRacingDemo`.

## Skill 34 — VxpSoft3D (raster 3D mềm cho MRE)

Header: `graphics/VxpSoft3D.h`. C API, caller owns buffers, integer-only.

```c
VxpeSoft3DTarget tgt = {fb, depth, 240, 320};
VxpeSoft3DCamera cam;  vxpe_soft3d_camera_init(&cam, 240, 320);
VxpeSoft3DMaterial mat; vxpe_soft3d_material_init(&mat, albedo565);
VxpeSoft3DLight light; vxpe_soft3d_light_init(&light);
/* bake object-space 1 lần lúc init, không tính lại mỗi frame */
vxpe_soft3d_bake_vertex_light(pos, nrm, NULL, illum, n, &light);
vxpe_soft3d_clear(&tgt, bg);
vxpe_soft3d_mesh16(&tgt, &cam, &mesh, &tex, &mat, NULL);
```

Quy tắc rút từ bug thật:

1. UV phối cảnh: `tu = iu/iz` trực tiếp (`iu = u_q8*S/z`, `iz = 256*S/z`).
   Thừa một hệ số `S/256` sẽ collapse UV 16× → mặt phẳng lì mà test đếm
   pixel không phát hiện. Regression bắt buộc: texture 2 texel khác màu +
   assert cả hai màu đều xuất hiện (`vxpe_soft3d_runtime`).
2. Tọa độ world của billboard/mesh là tuyệt đối theo camera
   (`dz = world_z - camera->world_z`); vật bám camera phải cộng offset
   camera mỗi frame (bug thuyền HarborDash25D).
3. Xoay dùng LUT sin Q14 tự build lúc init; depth buffer `static`
   (240×320×2 = 150KB), không để stack.
4. Verify on-device bằng PrintWindow đúng HWND + so sánh 2 frame;
   `ImageGrab` toàn màn hình dễ chụp nhầm cửa sổ IDE.

Bake offline: `engine/coremre/tools/vxp_bake_light.py mesh.json -o baked.json`.
Sample: `examples/SpinCube3D` (3D), `examples/HarborDash25D` (2.5D).

## Skill 35 — action2d (lõi game 2D hành động / platformer)

Sáu header trong `engine/coremre/include/action2d/`: `VxpTilemap2D`,
`VxpCamera2D`, `VxpBody2D`, `VxpCombat2D`, `VxpHud2D`, `VxpInputMap2D`.
Hướng dẫn đầy đủ: `docs/CORE_ACTION2D.md`; dự án tham chiếu:
`examples/VampireVeilDemo` (map 128×24 tile = 2048×384 px, 35 sprite, 14 slot
combatant, `MS 07–09` đo trên máy thật).

- Game chỉ sở hữu dữ liệu và thứ tự vẽ. Nếu `main.c` bắt đầu chứa code vật lý
  hoặc self-implement hitbox nghĩa là lõi thiếu primitive — sửa lõi, không
  viết glue.
- Hai `VxpeTilemap2D` view dùng chung một mảng `flags`: atlas nền opaque đi fast
  path `copy_tile`, atlas ledge có mask 1-bit để slab "rắn với mover, trong với
  blitter". `VxpBody2D` va chạm chỉ đọc `flags`, không đọc cell.
- Q8.8, không float, không chia. Một tuning `VxpeBody2DTuning` cho một
  archetype; flier = bảng tuning memset 0 (`gravity_q8 = 0`), không phải
  nhánh code riêng. `vxpe_combat_body_step/_control` là đường đi thật của mọi
  move; `vxpe_body_*` trực tiếp chỉ còn init/tuning/settle/touching.
- Hitbox luôn mirror theo facing: `out->x = facing ? bx + off_x
  : bx + body->w - off_x - w`. `off_x` âm là đòn đánh phủ cả hai phía.
- `map->pressed` chỉ tồn tại một frame sau `vxpe_input_update`; mỗi press đúng
  một edge. Pen không có key code nên virtual pad bơm mã giả
  (`PEN_LEFT 200`..`PEN_BURST 206`) vào `vxpe_input_press` — game không bao giờ
  thấy toạ độ, chỉ có một đường input để test.
- Bẫy chơi được chỉ thiết bị thật bắt được: cửa sổ verdict phải khoá input vài
  trăm ms (`g_title_ms > 400`, death `g_dead_ms > 1200`), nếu không nút nhảy
  làm chết nhân vật cũng bị đọc là "đóng panel". Menu UP wrap từ row 0 xuống
  row cuối — nếu row cuối là EXIT thì driver tự kill app và PrintWindow vẫn
  phát lại frame cuối: capture giống nhau từng byte = app đã chết, không phải
  treo (kiểm tra `Get-Process .CPU` flat + `EnumWindows` không có dialog).
- Cost vẽ phải đọc được từ screenshot: `g_frame_ms = vm_get_tick_count()` bọc
  `draw()` rồi in `MS n` ở góc thế giới không bao giờ vẽ gì. Host shim trả tick
  không chạy trong `draw()` nên host luôn `MS 00` — con số này chỉ có ý nghĩa
  trên máy thật.
- VXPEmu map `vm_get_removable_driver()` = `'e'` (`MreIO.cpp:562`) và
  `path_from_emu` trả về `%LOCALAPPDATA%\MREmu\fs\e\`, nên save của template
  (`vxp_public_cache.h`) nằm ở `fs\e\@vxp_<app_id_hex>\save.bin`. Muốn xác nhận
  persistence phải relaunch process rồi đọc lại menu — con số trên menu trong
  cùng một phiên không phải bằng chứng, vì `save_write` chỉ chạy khi chết, khi
  gặp NPC lưu, và khi destroy ngoài màn menu.
- Regression: `vxpe_action2d_runtime/_c_api`, `vxpe_combat2d_*`, `vxpe_input2d_*`,
  `vxpe_hud2d_*` (toàn bộ suite 31/31, 3.63 s — `tmp/sforge_full_ctest.log`).
  Twin `_c_api` compile header bằng C để game C không bị break khai báo chỉ-C++.
  VXPEmu single-instance: driver phải `taskkill` và
  chờ cửa sổ biến mất, nếu không sẽ test nhầm module cũ đã load.

## Skill 36 — sprite-forge bridge (art từ spec → header RGB565)

Route art thứ hai của engine: tác giả sprite bằng skill đã vendor
(`third_party/agent-sprite-forge/skills`: chỉ `codeart2d` + `generate2dsprite`,
MIT, commit `5324342f…`, digest 91 file / 3.304.730 byte = `44d74282…` ghi trong
`third_party/VENDOR-agent-sprite-forge.json`, tính trên byte đã commit và loại
`__pycache__`; `.gitattributes` pin tree này bằng `-text` nên `core.autocrlf`
không được phép làm lệch digest sau clone), rồi bake sang header C bằng
`tools/vxp_import_sprite_forge.py`. Engine không phụ thuộc gì tree vendored:
`.vxp` phát hành chỉ chứa header sinh ra. **Tree vendored chỉ đọc** — cần sửa gì
thì sửa bridge tool hoặc spec của project, không vá file upstream.

- Chạy mọi script bằng `D:/Program/Python/python.exe` với `PYTHONUTF8=1`.
  `python` trên PATH (msys) không có Pillow → ImportError trông như tool hỏng.
- Upstream từ chối `--output-dir` đã tồn tại và `--strict-qc` không publish gì
  khi fail: mỗi lần thử phải dùng thư mục mới, đừng "sửa tại chỗ".
- Input của importer có hai dạng: `*/frames/*.png` (loose, kèm `--variant`) hoặc
  `animation-clips.json` / `bundle/animation-clips.json` (tên frame, thứ tự,
  `duration_ms` từng frame, `loop`, `anchor_px` lấy từ manifest, và **mọi PNG
  được sha256 đối chiếu với manifest trước khi đọc pixel**).
- Output hai dạng: `--mode sprites` → bảng `VxpeSprite565` + enum chỉ số;
  `--mode atlas` → một atlas ô đều + `VxpeRectI[]` + `uint16_t[]` +
  `VxpeAnimClip` cho mỗi clip, tức `VxpTilemap2D` và `vxpe2d_anim_*` dùng trực tiếp.
- Hợp đồng byte (bắt buộc từ `VxpRender2D.cpp`): mask là bit `y*width+x`, MSB
  trước, **không pad theo row**; `pixels` = 0 tại pixel trong suốt; frame không có
  pixel trong suốt nào phải phát `mask=0, opaque=1` để ăn nhánh memcpy; atlas bắt
  buộc `stride == width` vì `mask_visible()` index bằng `width`, pad row là lệch
  mọi bit từ ô thứ hai trở đi.
- Gate fail-closed, override luôn tường minh: frame rỗng, sha256 manifest lệch,
  **RGB565 collapse** (hai màu nguồn về cùng một giá trị 565 — art mất nét mà
  screenshot không nói), size lệch manifest, atlas lẫn kích thước,
  `--max-dimension 255`, `--max-colors 32`, `--max-atlas-pixels 16384`. Alpha
  chỉ 1 bit: pixel alpha < 128 bị loại và phải báo số lượng.
- Header **không chứa đường dẫn máy**, chỉ digest manifest + digest từng frame.
  Nhờ vậy fixture golden diff được trên mọi máy; đổi tool có chủ đích thì phải
  regen `engine/coremre/tests/data/sprite_forge/fixture_*.h` trong cùng commit.
- Test: `vxpe_sprite_forge_c_api` đọc lại từng pixel qua `vxpe2d_blit`/`vxpe2d_anim_*`
  thật và compile bằng C99; `vxpe_sprite_forge_importer` chạy 14 check có tên cộng
  các exit-code gate. Debug không define NDEBUG — đã chứng minh bằng mutation
  (đổi một kỳ vọng → `Assertion failed`, rc=3), nên hai test này không rỗng.
- `anchor_px` là gốc canvas chung của cả bộ frame, không phải đáy khả kiến từng
  frame; importer chỉ ghi chú chứ không dịch chuyển gì. Muốn chân nhân vật chạm
  đất thì phải tác giả canvas như ô 16x26 của `VampireVeilDemo`.
- Giá đo được: import 12 frame 16x24 (4 clip) = 0.16 s, header 45.773 byte,
  9.792 byte `.rodata`; 3 frame slime 32x32 = 0.15 s, 6.528 byte `.rodata`.
  Round-trip header → PNG (`tmp/sf_preview.py`) đã xem bằng mắt: silhouette và
  palette giữ nguyên, nền xám đúng chỗ mask trống.


## Skill 37 — Kiểm chứng pen/touch qua VXPTest

Dùng khi thêm điều khiển cảm ứng, sửa input path, hoặc nghi "bấm không ăn".

### Hợp đồng

| Lớp | Trách nhiệm |
|-----|-------------|
| Guest `handle_penevt` | dispatch theo mã MRE: `VM_PEN_EVENT_TAP=1`, `RELEASE=2`, `MOVE=3`, `LONG_TAP=4`, `DOUBLE_CLICK=5`, `REPEAT=6`, `ABORT=7` |
| `EmulatorWidget` (`src/ui/EmulatorWidget.cpp`) | `mousePress → TAP`, `mouseMove (khi giữ) → MOVE`, `mouseRelease → RELEASE`, emit qua `touchInput(type, x, y)` với toạ độ **pixel thiết bị** |
| `EmulatorCore::penEvent` | chuyển tiếp vào guest, không diễn giải lại |
| Game | `TAP → touchDown`, `MOVE → touchDragged`, `RELEASE/ABORT → touchUp` |

Emit action Qt `0/1/2` là sai: guest không nhận TAP, và nếu release thành TAP
thì mọi thao tác bị nhân đôi. Đó là bug đã sửa ở `EmulatorWidget` (2026-10);
comment trong `EmulatorWidget.h` giữ hợp đồng này.

### Recipe đã kiểm chứng (Surface2DLab)

`VXPTest` là runner headless dùng chính `EmulatorCore`:

```bat
VXPTest.exe <app.vxp tuyệt đối> <seconds> <outdir> <script>
```

Panel của sample bắt đầu ở `BOTTOM_Y = 242`, nên tap phải có `y >= 242`; tap phía
trên chỉ di chuyển core. Card fixture (phím `7`) đóng khi bị tap, nên dùng card
làm "thước đo" trạng thái: tap đổi clip, mở card, rồi hash card đó và so golden.

```text
wait 1200
tap 120 270       # TAP + RELEASE sau 80 ms: g_clip_on 1 -> 0
wait 300
key 55            # mở card
wait 500
hash pen1         # == golden "card-clip-off"
key 55            # đóng card
wait 300
tap 120 270       # tap thứ hai: 0 -> 1
wait 300
key 55
wait 500
hash pen2         # == golden "card"
```

Kết quả thật: `pen1 = 0fc97cf7…` (khớp `card-clip-off`), `pen2 = 249c019c…`
(khớp `card`). Diễn giải:

- `pen1` khác `pen2` ⇒ TAP tới guest và đổi trạng thái;
- hai tap ⇒ hai lần đổi ⇒ mỗi tap đúng **một** toggle, `RELEASE` không bị đọc
  thành `TAP` (nếu sai, `pen1` sẽ bằng `card`);
- trước khi tap, hash frame idle là `1547ad46…` (khác cả hai) ⇒ app đang animate.

### MOVE / drag

Script chỉ có `tap`; chứng minh `MOVE` bằng GUI: drag trong viewport rồi so
framebuffer với lúc idle (Surface2DLab: ~9.155 px đổi so với ~1.705 px animation
nền), hoặc thêm verb `drag` vào `VXPTest` nếu cần lặp lại headless.

Chi tiết và gotcha: `docs/RUNTIME_VERIFICATION.md`.

### Triển khai

Sửa source chưa đủ: IDE resolve emulator qua `app/sdk_layout.py`
(`engine/coremre/sdk/vxpemu` → `%VXPE_VXPEMU%` → `deploy` → `build/Release`).
Phải build lại (MSVC/NMake), copy `VXPEmu.exe` (và `VXPTest.exe` nếu cần gate)
sang đúng đường dẫn đó, rồi chạy lại `screen_only_smoke.py` + pen check. Bản ở
`build-new\` không được IDE dùng.

Chi tiết: `docs/RUNTIME_VERIFICATION.md`.

## Skill 38 — Frame-hash golden cho sample

Dùng khi cần bắt regression raster mà test số liệu không thấy (vị trí pixel,
clip spill, alpha trộn, màu sai).

### Điều kiện của fixture

- Một màn/khu vực tĩnh mở bằng phím riêng (Surface2DLab: `7`).
- Không đọc tick, frame counter, random, palette/theme hiện tại.
- Vẽ bằng **đường code thật** của core (surface/primitive/clip/blend), không vẽ
  lại bằng tay cho khớp ảnh.
- Mỗi ô primitive tự có clip để lộ lỗi clip spill; thêm dải hatch hoặc hình
  tràn viền để thấy phần bị cắt.

### Harness

```bat
.venv\Scripts\python.exe reports\harness_surface2d_lab.py
.venv\Scripts\python.exe reports\harness_surface2d_lab.py --update
```

Harness: build ARM (`build_arm.bat`) → boot qua `VXPTest` → script `7`/`5`/`0`
→ so `card`, `card-clip-off`, `card-palette` với
`examples/Surface2DLab/tests/frame_hashes.json`. Hai assert ngữ nghĩa:
`card == card-palette` và `card != card-clip-off`.

- Thiếu `VXPTest.exe` → in `SKIP` + trả `0` (gate SDK không đỏ vì thiếu emulator);
  đặt `VXPE_VXPTEST` để trỏ bản có sẵn.
- Fail → in golden/actual, giữ `card*.bmp` trong thư mục `tmp/surface2d_lab_*`.
- Đổi primitive có chủ ý → `--update` và commit goldens cùng thay đổi.

### Chứng minh hash không rỗng

Sửa một tham số hình học nhỏ (bán kính sao 10 → 12 px), chạy harness: phải fail
cả ba frame; revert rồi chạy lại: pass. Không có bước này thì "PASS" chỉ là
hash của một ảnh chưa từng đổi.

Gate hiện chạy trong `run_windows.bat test` cùng các harness editor/SDK khác.


## Skill 39 — Pixel art lõi: palette index, Bayer dither, sub-pixel Q8.8

Dùng khi dựng game pixel-art (nhân vật theo bảng màu, fade/flash có alpha,
chuyển động chậm dưới 1 px) hoặc khi nghi "màu bở / animation giật". Hướng dẫn
đầy đủ + số đo: `docs/PIXEL_JOINT_TECHNIQUE.md`; ảnh kiểm chứng:
`reports/graphics-benchmark/pixelart_sheet.png` (census từng panel trong
`pixelart_sheet_log.txt`).

### Bằng chứng định lượng (đo 2026-10-22, `reports/pixeljoint-survey/survey.json`)

- 10 ảnh mới nhất trang chủ Pixel Joint: median **20 màu**, **10/10 ≤ 32**,
  10 màu đầu phủ **92.8%** pixel → `VXPE_PALETTE_MAX 32`, index 1 byte/pixel.
- Hai đầu ramp: bảo hoà trung bình **0.482** (tối) / **0.647** (sáng), tỷ lệ
  0.745 → `vxpe_pal_ramp_default()` đặt `sat_start = 191/256`.
- Trôi hue **trong một cụm hue**: trung bình **42.15°**, rộng nhất **88.36°** →
  `hue_start_q10 = -60` / `hue_end_q10 = 60` (±21°, tổng 42°). Con số cả-piece
  (mean 99.9°) là thước đo **sai** — nó so hue của các object không liên quan,
  đừng lấy lại để đặt preset.
- Đo lại (cần mạng): `python reports/harness_pixeljoint_survey.py`. Byte ảnh
  chỉ sống trong `tmp/`; chỉ measurement + URL + digest vào JSON.

### Chọn đường vẽ

- Sprite có palette → `vxpe_pal_blit`. `VxpeBlitPal` **không có** dst_w/dst_h:
  đường index là 1:1 có chủ đích. Character 32×24 2 frame: plane RGB565
  **1536 B** → indexed **768 B** + mask 1-bit dùng chung **96 B** + palette
  3×2 B. Cùng nội dung: indexed **0.0036 ms** vs 565 copy **0.0041 ms**, nhưng
  resize 565 lên 48×72 tốn **0.0713 ms** (~20×) — muốn to thì tác giả art to,
  không scale.
- Alpha/tint trong palette → `dither = 1` thay vì blend. Blit 16×24 alpha 136:
  blend **0.0081 ms** phát minh **190** màu ngoài palette, dither **0.0044 ms**
  phát minh **0** (blend đắt gấp **1.83×**). Fade toàn màn 240×320: blend
  **0.900 ms** + **76800** màu phát minh, dither **0.282 ms** + **0** (**3.19×**).
- Counter-case phải nói thẳng: gradient trời toàn màn Bayer **đắt hơn** plain,
  **0.120 → 0.192 ms (+60.2%)**, vì plain đã tự nóc ở bậc RGB565. Dither chỉ
  đáng khi có palette khoá; không có palette thì nó là chi phí thuần.
- Palette lock 240×320 lên 32 mục, một pass: không cache **26.294 ms**
  (342.4 ns/px), cache reset mỗi pass **0.526 ms** (6.8 ns/px), dithered
  **3.011 ms** (39.2 ns/px); cache ấm trên art đã khoá **0.546** vs **0.531 ms**.
  `VxpePalCache` (256 slot) bắt buộc reset khi palette đổi, nếu không index trả
  về thuộc palette cũ. Re-skin (hit flash / poison / team colour) chỉ là một
  palette write: `vxpe_pal_remap`, index plane giữ nguyên.

### Một pha điểm ảnh cho cả frame

`vxpe_bayer4` / `vxpe_bayer8` định nghĩa **một lần** trong `VxpRender2D.cpp`;
mọi đường dither (blit 565, blit index, palette lock, gradient, overlay fade)
threshold bằng `alpha > vxpe_bayer4[(y&3)*4 + (x&3)] * 17`, và `alpha >= 255`
sở hữu toàn bộ ô. Hai ma trận khác nhau trên cùng frame đọc ra là nhiễu.

### Sub-pixel

- Cấm `>> 8` tại chỗ vẽ. Giữ Q8.8 rồi `vxpe_spx_screen_q8(world, origin)` —
  làm tròn **một lần sau khi trừ**; round riêng từng operand có thể lệch nguyên
  1 px vì world và camera mỗi bên mang bias nửa pixel và không có lý do gì để
  chúng triệt tiêu.
- `VxpeSpxWalker` cho chuyển động chậm: 96 tick ở 85/256 px/tick — `floor` chỉ
  dịch **31** lần và luôn **trễ** (worst 255/256 px, đi sớm 0 lần), walker dịch
  **32** lần, sai số worst **117/256** px, sớm 64 / trễ 32: sai số đối xứng,
  không tích luỹ. Tick **4.6 ns**.
- `vxpe_spx_walk_settle()` khi chạm đất (giữ fraction 0.6 px khiến round frame
  sau kéo xuống 1 px → idle animation nhấp nhô); `vxpe_spx_walk_shift()` cho
  knockback/apex (giữ fraction); `vxpe_spx_walk_place()` teleport. Đổi tốc độ
  phải dùng `vxpe_spx_walk_set_vel()`, không gán thẳng `vel_q8`.
- Camera shake vào `origin` **trước** phép trừ, không cộng sau khi round.
- Ba hàm convert là `static inline` trong header để mỗi sample tree không phải
  link thêm object file; **walker nằm trong `VxpSubpix2D.cpp`**, nên source này
  bắt buộc phải có trong `COREMRE_SOURCES`.

### Gate

- ctest: `vxpe_palette2d_runtime/_c_api`, `vxpe_dither2d_runtime/_c_api`,
  `vxpe_subpix2d_runtime/_c_api` (suite đầy đủ **39/39**); twin `_c_api` compile
  header bằng C99 cho game C. Fixture checksum `8CDC127A32C5A4A9`.
- `reports/harness_pixelart_sheet.py`: build `vxpe_pixelart_sheet` (xoá exe cũ
  trước, binary stale làm gate trông như pass), chạy, đọc PPM 640×768, kiểm mỗi
  panel có >1000 px lệch nền tự suy ra, tự viết PNG bằng stdlib, ghi census vào
  `pixelart_sheet_log.txt` rồi **xem ảnh thật**; `--benchmark` chạy lại
  `vxpe_graphics_benchmark` và lưu stdout nguyên văn.
- `VxpeBlit565.clip_x/clip_y` là **toạ độ framebuffer**; struct 0-init nghĩa là
  clip rỗng → không vẽ gì mà vẫn "không phát minh màu". Mọi assert "0 màu phát
  minh" phải đi kèm số pixel thực sự đổi. Đã chứng minh bằng red gate K: đặt
  lại `clip_x = clip_y = 0` → `P1 bayer sprite: 0 of 38400 pixels changed`,
  **6 FAILURES**, harness abort; revert rồi chạy lại → pass.
- `tools/pack_core.py` chặn public header có `.cpp` chưa khai báo trong
  `COREMRE_SOURCES` (chính gate này bắt được `VxpSubpix2D.cpp`: package "đẹp"
  nhưng chết ở bước link của project dùng nó). Đổi core xong:
  `python tools/pack_core.py` rồi `python tools/verify_core.py`, và build ARM
  một sample (`examples/VampireVeilDemo/scripts/build_arm.bat`).

## Skill 40 — Bộ cài Windows: một MSI duy nhất, trình cài đặt nằm trong MSI

Artifact Windows phát hành chỉ còn `dist-installer/VXPEngine-2.0.0-x64.msi`.
Bootstrapper `Setup.exe` một file và script NSIS đã nghỉ (script cũ nằm ở
`_archive/nsis-installer-20261023/`). MSI phải tự trả lời double-click bằng đúng bộ
trang mà NSIS từng cho: chào mừng → chọn thư mục → xác nhận → tiến trình → hoàn tất.

### Nguồn và gate

- Wizard là fragment dùng chung `packaging/windows/VXPEngineUi.wxs`
  (`WixUI_InstallDir` + `WIXUI_INSTALLDIR=INSTALLFOLDER` + hai Publish bỏ qua trang
  licence); `VXPEngine.wxs` chỉ `<UIRef Id="VXPEngineWizard" />`.
- `packaging/windows/installer_ui.ps1` → `Assert-WizardUi` đọc **database của MSI đã
  link**: bảng Dialog/Control/ControlEvent, trang nào *thắng* mỗi hop (so `Ordering`
  cao nhất, chỉ tính dòng mà điều kiện không sai trên máy chưa cài gì — Kleene
  three-valued), `WIXUI_INSTALLDIR`, `Directory.DefaultDir`. Chạy trong
  `build_release.ps1` ngay sau `light`, và trong `test_installer.ps1` ở **cả hai**
  nhánh admin / không admin.
- `packaging/windows/test_wizard_ui.ps1` dựng package probe per-user từ **chính fragment
  đó** rồi đòi gate đỏ với ba mutant (mất hẳn wizard / mất licence-bypass /
  `WIXUI_INSTALLDIR` trỏ sai thư mục) và xanh với bản gốc. Thêm `-Walk` gọi
  `walk_wizard_pages.ps1` chụp ảnh từng trang thật → `reports/wizard-pages/`.

### Bẫy đã trả giá

- `<Property>` đặt trong fragment mà UI không tham chiếu → `light` bỏ im, bảng Property
  không có `WIXUI_INSTALLDIR`, wizard mở ra trang thư mục rỗng.
- WiX v3 tên trang hoàn tất là `ExitDialog` (`FinishDlg` là v4); `InstallFinalize` thuộc
  `InstallExecuteSequence` chứ không phải `InstallUISequence`.
- Cột sequence tên là `Action` (không có `_` cuối), trong khi `ControlEvent` dùng
  `Dialog_`/`Control_`; `Directory` có `DefaultDir`, không có `Target`.
- PowerShell biến không phân biệt hoa/thường: tham số `$Database` đá COM handle
  `$database` thành string. SQL luôn bọc nháy đơn — backtick của `Value`/`Table` bị
  escape thành ký tự điều khiển.
- Dialog MSI đóng trên class `MsiDialogCloseClass` và ở **tiến trình msiexec thứ hai**;
  `PrintWindow` không vẽ hàng nút Back/Next → chụp bằng `CopyFromScreen` sau
  `SetProcessDPIAware()` (125% scaling cắt mất đúng dải nút).
- Nhận diện trang theo **chữ trên trang**, không theo HWND: handle bị cấp lại ngay khi
  dialog đóng, nên walk theo handle đọc nhầm sang trang kế tiếp và báo giả rằng trang
  thư mục bị bỏ qua. `VerifyReadyDlg` cũng chứa chữ `&Change` của tập nút maintenance —
  thứ tự match là bắt buộc.

## Skill 41 — Khung hình console: index plane + hai chế độ trình bày vào panel khác hình với khung vẽ

Dùng khi game phải vừa trong một cửa sổ nhỏ hơn/khác hình dạng với khung vẽ (panel
160×128 giữa màn 240×320, letterbox, crop an toàn), hoặc khi cần tiết kiệm bộ nhớ
đệm lớn nhất của app. Mẫu chuẩn: `examples/PocketGearDemo` (App ID 7490181, 240×320,
khung index 160×144). Trang kỹ thuật: `docs/POCKETGEAR_PRESENTATION.md`. Nguồn:
`reports/reference/ESPboy_GameGear/` + `reports/espboy-gg-survey/survey.json`.

### Công thức

1. Game vẽ vào `static uint8_t g_frame[FW*FH]` (một byte một pixel), không phải
   framebuffer. 160×144 = 23.040 B so với 46.080 B RGB565.
2. **Vẽ HUD vào trong plane đó.** HUD dán đè sau lưng thì không bao giờ gặp bộ
   resample, và người chơi không thấy gì khi đổi chế độ.
3. Một hàm `lcd_present()` duy nhất chạm vào rect panel:
   - *Scaled*: LUT `(i*FW)/LCD_W`, `(i*FH)/LCD_H`, một tap 50/50 **trên trục đang
     bỏ dòng ảnh**; bỏ qua blend khi hai tap cùng màu
     (`a == b ? a : BLEND_50(a,b)`).
   - *Crop*: 1:1, `(FW-LCD_W)/2` cột mỗi bên, `ANCHORS[y0]` cho phần cắt dọc.
   Panel đúng bằng `FW` thì bảng X suy biến thành identity và crop không cắt cột
   nào — vẫn giữ hai LUT và vòng lặp chung, chỉ tap phải nhảy sang trục dòng.
4. Blend RGB565 integer: `((a&b) + (((a^b) & 0xF7DEu) >> 1))`. `0xF7DE` là mask
   **duy nhất** đúng floor-mean trên buffer native; mask của upstream (`0xDEF6`)
   chỉ đúng khi pixel đã đảo byte — đo: native+`0xDEF6` lệch tới 36/64 bậc xanh lá.
5. Ưu tiên sprite kiểu `merge_lut`: byte nền = index 5 bit | flag 0x20, màu 0 là
   lỗ, sprite đầu chạm thắng → blit chỉ cần test `!= 0`, **không cần mask plane**.
6. Combo đổi mode: latch khi cả hai phím cùng giữ, debounce 2 frame, và để đường
   một-key **chết có chủ ý** nếu một-key đã có nghĩa với hệ máy đang mô phỏng.
7. Offset của LUT là bẫy số một: hằng số của thiết bị gốc cộng thêm gốc của cửa sổ
   visible (`48 +`, `24 +`) chỉ đúng khi buffer lớn hơn khung hình (VDP 256×192).
   Plane đã cắt sẵn cửa sổ visible thì bỏ hằng số đó.
8. Tap hàng xóm có ràng buộc biên mà người ta hay quên: tap `row[sx+1]` trên bảng X
   identity đọc `g_frame[FW*j + FW]`, tức **một byte ngoài plane** ở pixel góc dưới
   phải. Tap dọc (`row`/`row + FW`) thì dòng chạm tối đa là `FH-1`, luôn trong.

### Gate

`reports/harness_pocket_gear.py` (đã nằm trong `run_windows.bat test`), golden ở
`examples/PocketGearDemo/tests/frame_hashes.json`:

- 5 label đóng băng: `card`, `card-again`, `crop-y8`, `crop-y16`, `crop-y0`.
- Assert ngữ nghĩa: `live-a != live-b`; `card == card-again` (đóng băng, không phải
  tạm dừng); bốn presentation đôi một khác và khác mọi frame live.
- **Không** golden hoá frame live: sim tiến theo tick nên số frame tại một mốc thời
  gian thật đổi giữa các lần chạy (49..64 frame/12 s).
- Card phải chốt cả **phase animation** và mọi decay trong shell (bar PSG), nếu
  không hash trôi theo `g_tick`.
- Chứng minh gate cắn bằng mutation một-số cho *từng* đường. `reports/mutate_pocketgear_geometry.py`
  (chạy tay: nó sửa `src/main.c`, build, so golden, rồi restore và build lại bản
  nguyên vẹn; kết quả đo 2026-10-23):

  | mutation | label đỏ |
  | --- | --- |
  | `CROP_X +1` cột | `crop-y0`, `crop-y8`, `crop-y16` |
  | `LCD_W 160→156` | cả 5 |
  | pick Y `+1` dòng | `card`, `card-again` |
  | bỏ blend ở scaled | `card`, `card-again` |

### Bẫy đã trả giá

- `for (row = FH/PG_TILE; row < LVL_H; ++row)` với cửa sổ 144 dòng và tile 8 px là
  `18..18` → màn chơi **không vẽ gì cả**, mọi assert vẫn xanh. Chỉ contact sheet nhìn ra.
- Tile trời lặp trên ~84 dòng air: 4 pixel sáng trong tile 8×8 thành lưới chấm chéo.
  Tile lặp thì **phẳng**; gradient và sao để vào strip không tile.
- Ngân sách dọc của shell phải tính trước: một block đặt ở `DPAD_CY + 44` (=306, cao
  34 px) tràn quá SH=320, sprite biến mất và chữ đè viền.
- `key` của VXPTest nhấn một mã 180 ms, không diễn đạt được hai-phím-cùng-giữ →
  combo latch chỉ xác minh bằng tay; thêm vào harness một tap-target tương đương
  một-ngón (`ACT_MODE`) để gate vẫn đi được đường đó.
- Nới panel thì **kiểm tra dải nhãn hai bên bằng mắt, không bằng counter**. Panel
  160 cột kéo bezel thành 32..208, đúng phần đất của nhãn `LFT`/`RGT` (21..39,
  209..227) trên cùng dải hàng; chip mode ăn theo `BEZEL_X/BEZEL_W` nên viền của nó
  đè lên nhãn. Fix: `CHIP_X = LCD_X + 2`, `CHIP_W = LCD_W - 4`, và PSG dùng chung
  hai hằng đó để hai readout dưới màn thẳng cột. Frame-hash gate vẫn xanh toàn bộ
  trước khi nhìn ảnh.

## Skill 42 — Đưa gói coremre đã ký vào một host ARM thứ hai

Dùng khi phải chứng minh lõi đóng gói (`packaging/coremre/<ver>/`) dùng được ngoài
cây engine — ví dụ với một emulator ARM khác không phải VXPEmu — hoặc khi cần biết
một app build từ **gói** có ra khung hình giống hệt bản build từ `engine/coremre`
không. Mẫu đã làm: VXPQeaf (`D:\MRE\VXPQeaf Emu`, Unicorn ARM Thumb, MSVC host,
firmware phân giải theo **tên symbol**). Trang kỹ thuật: `docs/QEAF_INTEGRATION.md`,
gate: `reports/harness_qeaf_core.py`.

### Công thức

1. **Chọn gói theo digest, không theo version.** Hai gói cùng tên `2.0.0` có thể
   khác nội dung thật: bản cài ở `C:\Program Files\VXPEngine` có 271 tệp và
   **không** có `VxpPalette2D.h`, bản trong work tree có 327 tệp và có. Bộ chọn
   phải chạy `tools/verify_core.py` (chữ ký RSA + SHA-256 từng tệp) rồi đòi mọi
   header app sẽ include phải tồn tại trên đĩa, và in digest của manifest đã chọn.
2. **Truyền gói bằng `-DCOREMRE_PACKAGE_DIR`**, không copy source sang repo host.
   `cmake/UseCoremre.cmake` tự `add_library(coremre STATIC ...)` từ `src/` của gói.
   Khóa ký không bao giờ rời khỏi engine — gói chỉ mang public pem.
3. **Ép build vào cây riêng** (`build-coremre-package/`) thay vì `build-arm/`, nếu
   không sẽ phá đúng cái build mà frame-hash gate đang tham chiếu.
4. **So framebuffer, đừng so log nạp.** Host kiểu func_map trả NULL kèm warning
   khi thiếu symbol — app vẫn "chạy", chỉ là im lặng làm hỏng một nửa tính năng.
   Số `vm_get_sym_entry` và số lần `-> 00000000` là để đọc, không phải để PASS.
5. **Grab ở độ phân giải gốc**, không chụp cửa sổ. Host nào cũng có một đường ghi
   framebuffer thô (VXPQeaf: `ShotRec::capture()` sau khi `sf::Image::create`);
   ảnh đó so được trực tiếp với golden VXPEmu từng điểm ảnh.
6. **So cả hai thứ tự kênh và in cả hai con số.** Đừng âm thầm sửa ảnh cho khớp:
   lệch R/B là lỗi của host và phải hiện ra trong bảng kết quả.
7. **Chừa một ảnh đối chứng.** Thêm khung hình *chưa* đóng băng fixture: cùng tool
   phải báo khác hàng nghìn điểm ảnh. Không có dòng đó thì "0 điểm ảnh khác" chỉ
   chứng minh tool không nhìn thấy gì.

### Gate

`reports/harness_qeaf_core.py` (đã nằm trong `run_windows.bat test`):

- headless: verify gói → đủ header → mọi ảnh chụp đã lưu khớp golden → đột biến
  1 điểm ảnh phải FAIL → host vẫn còn lỗi tráo kênh.
- `--build`: xoá cây build, cross-build sạch, so `sha256(.vxp)` với lần trước
  (build không tái lập được là FAIL).
- `--live`: boot host, bấm phím ghim card, chụp, so. Cần desktop.
- Không có host thì in `SKIP` và exit 0 — máy thiếu emulator không được làm đỏ bộ test.

Số đã đo (2026-10-23, panel 160×128; `reports/qeaf/integration.json` +
`reports/qeaf/compare-*.json`): `.vxp` build từ gói **391.911 B**,
`sha256 3b0a65af…51ed` giống nhau qua ba lần build sạch; khung hình khớp golden
**0/76.800** điểm ảnh khác (sau khi đổi kênh R/B — ảnh ghi ra lệch **66.382** điểm);
ảnh chụp lúc còn chạy khác **1.115**; build từ gói nhỏ hơn build từ work tree
**3.432 B** (snapshot trễ hơn source, không phải lỗi).

### Bẫy đã trả giá

- Host nhiều lõi: không truyền `-n` thì VXPQeaf khởi động sidecar Kotlin, cái **không
  nạp được ELF ARM** và thoát mà không báo gì ra màn hình. Log chỉ dừng ở
  `JVM sidecar runtime: ...java.exe`.
- PowerShell + native args: `-DMRE_SDK=$env:MRE_SDK` ở vị trí bareword **không được
  mở rộng**, cmake nhận đúng chuỗi `$env:MRE_SDK`. Và `"a" + "b", "c"` trong
  `@(...)` parse thành `"a" + ("b","c")` → cả danh sách define dồn một tham số.
  Nối chuỗi nào bọc ngoặc cái đó.
- Click vào UI của host đua với activation: cú đầu sau `SetForegroundWindow` bị
  ImGui bỏ. Phải settle ~1,5 s và retry, nếu không gate đỏ ngẫu nhiên.
- Ảnh chụp của host có thể sai thứ tự kênh trong khi ảnh trên màn hình đúng —
  hai đường render khác nhau dù cùng một buffer.
- Host ghi log debug bằng đường dẫn **tương đối** (`ArmApp.cpp:85`), nên phải đặt
  CWD vào temp dir nếu không muốn rác rơi vào thư mục đang gọi script.
- Host không kiểm chữ ký app (`ArmApp.cpp:43-53` chỉ nhìn magic byte `\x7fELF` /
  zlib): một `--live` xanh **không** nói gì về đường ký. Check ký duy nhất ở đây là
  `verify_core.py` trên gói lõi.

## Skill 43 — Đóng gói và ký `.vxp`: hai đường ký, một phán quyết

Dùng khi phải biến một project thành file đưa lên máy bán lẻ được, hoặc khi cần
biết một chữ ký có thật sự không đổi hành vi không. Mẫu đã làm:
`examples/PocketGearDemo` → `pocket_gear.vxp`. Trang kỹ thuật:
`docs/VXP_PACKAGING_SIGNING.md`, gate: `reports/harness_pocket_gear_signed.py`,
script project: `scripts/build_arm_signed.bat` + `tools/sign_build.py`.

### Công thức

1. **Đóng gói trước, ký sau, và đếm byte.** Gói là output của `build_arm.bat`
   (`build-arm/main/<app>.vxp`); ký chỉ là lần viết cuối vào trailer 86 byte:
   `MARKER B4 56 44 45 31 30` + LE32 cert id + 64 byte chữ ký + LE32 tagpos + 8
   byte 0.
2. **Biết mình đang dùng đường ký nào.** Engine có hai đường và chúng không thay
   được cho nhau:
   * `engine/coremre/tools/vxp_signer.py` — RSA-**SHA1** bằng khóa RSA-512 engine
     tự sinh cho cặp App ID/Vendor
     (`%LOCALAPPDATA%\VXPEngine\signing\apps\<appid>-<vendor>\private.pem`).
     File ra đời có certid 100 và chữ ký khác 0, nhưng ROM giải mã bằng khóa
     cert100 công khai → **chỉ máy dev/VXPEmu**.
   * `vxpsign.exe go` với khóa cert100 trong keystore — RSA-**MD5** trên
     `MD5(MD5(part1) + MD5(tags))` → **mọi máy S30+**.
3. **`will-run` là phán quyết duy nhất.** `vxpsign info` in `S30+: PASS` cho cả
   bản dev, vì nó chỉ đọc certid và đếm byte khác 0. `will-run` chạy đúng phép
   giải mã RSA mà firmware chạy. Gate phải **đòi** hai cái bất đồng ở bản dev —
   nếu không, ngày `info` biết kiểm khóa, gate chuyển sang xanh giả mà không ai hay.
4. **Chứng minh ký là trung tính bằng ba lớp**, không bằng một:
   cùng kích thước → đúng N byte khác và chúng nằm trong vùng chữ ký + 1 byte
   cert-id của bảng tag → rồi chạy lại **đúng tour VXPTest của gate chưa ký** trên
   file đã ký và đòi toàn bộ frame golden khớp.
5. **Khóa không vào project.** Truyền khóa cho `vxpsign` bằng **tên tệp trần** với
   CWD là keystore; trong project chỉ có đường dẫn keystore, và nó đọc được từ
   `VXPE_KEYSTORE` / `VXPE_RETAIL_KEY`. Sau khi xong, gọi
   `signing_service.leaked_signing_artifacts()` và đòi rỗng.
6. **App ID / RAM lấy từ descriptor**, đừng nhớ tay. `mre.ram_kb` phải là 800:
   VXPEmu cộng `max(512 KiB, tag*1024)` rồi trừ segment đã nạp khỏi đó — mã bị
   tính hai lần, nên tag 512 KB làm `vm_malloc` fail ngay cả khi app chỉ cần 512.

### Gate

`reports/harness_pocket_gear_signed.py` (đã nằm trong `run_windows.bat test`):
container (kích thước không đổi, chỉ byte cert-id + vùng 64 byte chữ ký bị viết)
→ ba `will-run` (UNSIGNED / REFUSES / RETAIL WILL OPEN) → boot + 5 frame golden.
`--shots` giữ ảnh của bản đã ký trong `reports/pocketgear/signed/` để xem bằng mắt.
Máy không có keystore thì in `SKIP`, exit 0.

Số đã đo (2026-10-23, `reports/pocketgear/signing.json`): gói **395.343 B**,
`sha256 65cfbbef…6c1d`, tagpos **394.924**; bản retail **cùng 395.343 B**, lệch đúng
**65 byte** = 1 byte tag tại offset **394.961** (`0x01`→`0x64`) + **64/64** byte chữ
ký, byte cuối khác nằm ở 395.330 (trong trailer); bản dev **395.333 B (−10)** vì
signer còn viết lại tag IMSI thành `*` (byte độ dài 12→2 tại 395.037) và đổi **133**
byte tag; cả hai bản đều `info=PASS`, `will-run` thì REFUSES so với RETAIL WILL OPEN;
bản đã ký khớp **5/5** frame golden (`state=Stopped frames=62 fps=5`).

### Bẫy đã trả giá

- **Lệch kích thước = có gì đó đã đóng gói lại**, không phải "đã ký". Đường retail
  đọc 65 byte và viết 65 byte.
- **Cert id ROM đọc nằm ở bảng tag, không ở word trailer.** Bản retail thật có
  trailer `const=…01000000` (cert id 1) mà vẫn mở được; bản dev có `…64000000` mà
  vẫn bị từ chối. Tool chỉ soi trailer sẽ đoán sai cả hai.
- **`vxp_signer.py` để lại backup theo timestamp mỗi lần ký**
  (`_backup()`, không có cờ tắt). Gate ký ở mọi lần test sẽ tích ~395 KB/lần —
  phải tự dọn, giữ đúng một bản.
- **`.bat` cần CRLF** còn `* text=auto` trong `.gitattributes` lưu bằng LF; file
  batch toàn LF parse sai ngay trong khối `( ... )`, và triệu chứng là
  *"The filename, directory name, or volume label syntax is incorrect"* chứ không
  phải lỗi cú pháp.
- **`for /f` không parse được đường dẫn có dấu ngoặc kép**, kể cả khi chính lệnh đó
  chạy tốt khi gọi trực tiếp. Để logic trong Python, batch file chỉ gọi script.
- **Console cp1252**: chuỗi trả về từ `signing_service.describe()` đầy dấu tiếng
  Việt và thành mojibake khi in qua `cmd`. Script mà batch gọi phải in ASCII.
