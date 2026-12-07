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

## Skill 44 — Chuyển hiệu ứng shader của editor ảnh thành lõi integer RGB565

Áp dụng khi nguồn cảm hứng là một editor GPU (Pixelorama, Aseprite, Godot shader)
và đích là framebuffer MRE 240×320: không float, không heap, không chia biến
(ARMv5TE). Sáu module A–F của v4.17 là kết quả của quy trình này.

### Công thức

1. **Khóa bằng chứng trước khi code.** Harness đọc bản clone chốt ở một commit và
   ghi từng fact kèm `file:line` + sha256 của file đó
   (`reports/harness_pixelorama_survey.py` → `reports/pixelorama-survey/survey.json`,
   57 fact / 27 file). Không port một công thức chưa đọc tới dòng shader; ví dụ
   `Posterize.gdshaderinc` làm tròn **hai lần** (+d rồi −d, mix theo parity 2×2),
   nên posterise `n` bậc cho `n+1` giá trị chứ không phải `n`.
2. **Giữ khoảng hở lại thành tài liệu.** Ba mode của Pixelorama (ERASE,
   INTERSECTION, MATCH_COLORS) cần destination alpha mà target opaque không có, và
   PASS_THROUGH là bookkeeping của layer group. Vẫn liệt kê chúng trong bảng mode
   để khoảng hở nhìn thấy được, thay vì âm thầm thu hẹp tập hợp.
3. **Float → integer có ánh xạ, không có nội suy.** Tỉ lệ (burn/dodge/divide)
   thành bảng reciprocal Q8, `sqrt` thành bảng Q8, index của ramp thành shift +
   clamp vì sampler upstream là `filter_nearest, repeat_disable`. Bảng được tính
   theo luật đã đo, không theo cảm giác.
4. **Mỗi hiệu ứng phải có một luật kiểm chứng được**, không phải một ảnh mẫu:
   bất đẳng thức per-channel theo công thức shader; đếm hình học chính xác (nhẫn
   vuông = `side + 2*width`, inside ăn đúng `width`, để lại `(side-2*width)²`);
   thứ tự kernel (`width−|i|` < `floor(sqrt((width+0.5)²−i²))` < `width`) buộc
   thứ tự số ô vẽ được; idempotence (recolour chạy hai lần = 0 điểm đổi); và
   **bất đẳng thức giữa hai dạng lưu trữ**: sprite index-plane qua palette và
   plane RGB565 cùng ảnh phải khác nhau 0 điểm ảnh.
5. **Một screen phase duy nhất.** ô dither lấy từ **tọa độ màn hình** (mask, không
   chia), và ownership là `coverage >= threshold` theo `modified_uv < threshold ?
   0 : 1` của shader, không phải `>`. Lệch một cạnh so với hình láng giềng đọc ra
   thành viền dither bị dời.
6. **Ma trận là tham số, không phải field của struct.** `VxpeBlendOp` có
   `dither` 1 byte; game khai báo struct rồi fill bốn field sẽ đưa một con trỏ
   chưa khởi tạo vào renderer — đó là crash trên thiết bị, không phải lỗi biên dịch.
   `vxpe2d_blend_rect_pattern(..., pattern)` chọn theo hướng đó.
7. **Định giá từng arm.** Mỗi mode/mỗi dạng phải có ns/px trong **cùng một run**;
   nếu chưa đo thì ghi rõ chưa đo (v4.17 chỉ định giá 15/21 blend mode). Chi phí
   là chỗ quyết định: outline bậc hai theo `width`, shadow chỉ 1.43× blit thường,
   recolour dạng palette rẻ hơn dạng quét điểm ảnh theo đúng nghĩa "một lời gọi vs
   mỗi điểm một lần".
8. **Contact sheet tự assert + harness giữ ảnh.** Sheet vẽ rồi kiểm invariant của
   chính nó; harness build, chạy, bắt mỗi panel còn pixel, bắt mỗi dòng timing khác
   0, và convert PPM→PNG bằng stdlib để sha256 trích trong docs tái lập được.

### Gate

```text
python reports/harness_pixelorama_survey.py
python reports/harness_pixelorama_sheet.py --benchmark --frames 16
cd engine/coremre/build-vxpgdx-tests && cmake --build . && ctest
python reports/harness_arm_core_gate.py
python tools/pack_core.py && py tools/verify_core.py
py reports/harness_qeaf_core.py --build
```

Số đã đo (2026-10-27): ctest **53/53** trong 4.72 s, 14 target mới cho bảy module
(riêng 14 target đó 0.72 s, bảng 14 dòng giống nhau qua ba lần lặp);
sheet 640×1024, sha256 `1e3b0824…8a7c91` (`1e3b08247b24407f1d05092febed75dc8d9da565cb3d29b9fa4ec637cd8b1a72`),
7.842 màu, mỗi panel 18.352–43.370 điểm khác backdrop, fixture checksum
`F4491E068E52B28E`; ARM gate **11/11** nguồn với `-mthumb -march=armv5te
-fno-exceptions -fno-rtti`, 0 warning, `.data`/`.bss` rỗng, `.rodata` = 0 ở năm
module Pixelorama (blend 384 B, dither 382 B + 48 B `.data.rel.ro`); gói
**361 tệp** / 16 file `docs/`, manifest `f44377e713d9d93a`, zip 1.003.454 B, verify
OK cả repo lẫn bản cài (hai manifest bằng nhau, đã kiểm bằng sha-256 trực tiếp; hai
lần pack liên tiếp trên cùng input cũng ra đúng manifest đó);
`vampire_veil.vxp` 488.999 B; cross-build từ gói 395.343 B tái lập digest
`81a58368c4af4e32…` — không đổi qua cả tám thế hệ manifest gói (bảy lần dịch), 12 lần
chạy 8.9–11.1 s, sáu lần re-baseline xen sáu lần reproduced.

### Bẫy đã trả giá

- **`0.0` không phải "miễn phí"**, đó là đồng hồ host chưa phân giải. Năm arm cursor
  của module F ship thành `0.0` cho tới khi các lời gọi được gộp 4096 lần rồi chia.
  Giờ harness fail khi một dòng có `ns/` mang giá trị 0.
- **Nhãn in đè ảnh tạo ra lỗi không phải lỗi vẽ.** Hai panel "hai dạng lưu trữ phải
  giống nhau" lệch 18 và 23 điểm ảnh chỉ vì chữ. Sheet giờ đo nhãn bằng
  `vxpe_font_measure`/`vxpe_font_height` + `INK_SLACK = 2` và fail khi nhãn không
  nằm trong khe hoặc tràn sang ô kế bên.
- **Header public có `.cpp` nhưng chưa vào `COREMRE_SOURCES`** thì gói vẫn "đẹp" và
  chỉ chết ở bước link của project dùng nó — `pack_core.py` chặn ngay khi đóng gói.
- **Một build tree lạc trong `engine/coremre/tests/`** (do ai đó `cmake -S tests`)
  bị copytree nguyên si vào gói: manifest 1.371 tệp, vẫn ký và verify OK. Bộ lọc
  vết build + vòng quét trước khi ghi manifest là gate mới của `pack_core.py`.
- **Gate so digest mà không hỏi input có đổi không** sẽ fail oan đúng lúc phát hành
  lõi: `3b0a65af… → 81a58368…` là lõi to ra, không phải build không xác định. Điều
  kiện đúng là *cùng manifest mà khác digest* mới là FAIL.
- **Docs đã ship không được link tới file không ship.** `pack_core.py` quét mọi
  `](Something.md)` trong `docs/` của gói và từ chối pack (`tools/pack_core.py:144-154`);
  chính nó đã chặn phiên này khi `PIXEL_JOINT_TECHNIQUE.md` link
  `QEAF_INTEGRATION.md` — sửa đúng là ship thêm trang đó (360 → 361 tệp), không phải
  bỏ link.
- **Một trang docs đã ship không được trích digest manifest của gói chứa nó.**
  `manifest.json` lưu sha-256 của từng file và `docs/` nằm trong đó, nên con số vừa
  in ra đã sai ở lần sửa docs kế tiếp: phiên này manifest dịch năm lần
  (`30d7… → 2fbd… → bb41… → 102b… → a241… → a857…`) mà không một dòng code nào đổi,
  và digest `.vxp` vẫn nguyên `81a58368…` — chứng chỉ trắng cho việc docs là
  build-neutral. Giá trị sống để tra là `package_build.package_manifest` trong
  `reports/qeaf/integration.json`, do gate ghi mỗi lần chạy.
- **`colors` của posterise không đơn điệu** theo số bậc nhìn thấy: double-rounding
  làm alias các band sau mã 29 (đỏ/xanh) và 51 (lục), nên `colors 35` có thể thô hơn
  `colors 32`. Tài liệu hóa thay vì kẹp im lặng.
- **Với pixel art, chọn dither vì màu chứ không vì giờ**: nhánh blend bịa 9.719 màu
  ngoài cặp backdrop/source, nhánh dither bịa 0, còn chênh lệch thời gian ở cỡ 384
  điểm thì hai chiều đổi chỗ giữa các run.
- **Onion skin là feature editor/debug**: sáu ghost trên một sprite 16×24 = 29.875 ns
  so với 3.375 ns cho riêng frame (8.9×). Và `vxpe2d_anim_update` trên clip *có*
  tag/mode đắt gần gấp đôi clip LEGACY (27.19 vs 14.74 ns/call) kể cả khi game
  không dùng tag.
- **Chạy lại benchmark là đổi số trong docs, không phải chỉ đổi artifact.** Hàng ns
  của phiên này lệch có hệ thống giữa hai run của đúng một lệnh (multiply 51.3 →
  50.8, luminosity 85.7 → 87.6, LEGACY update 13.20 → 14.74) trong khi fixture
  checksum, sha256 ảnh và mọi con số đếm được lặp lại y hệt. Docs vì thế chỉ được
  trích ns của **tệp log đang nằm trong repo**, và các phát ngôn cross-run phải
  bám vào số đếm (màu tự sinh, số ô, kích thước ring) chứ không bám vào ns.
- **Trước khi sửa một con số trong docs, phải hỏi trang đó trích tệp nào.**
  `vxpe_graphics_benchmark` in cả hàng pixel-art lẫn hàng Pixelorama A–F, và
  `--benchmark` ghi đè `pixelorama_run_log.txt`; `PIXEL_JOINT_TECHNIQUE.md` thì trỏ
  `pixelart_run_log.txt` (tệp cũ, không bị ghi đè). Lấy log mới đi "đồng bộ" trang
  cũ sẽ làm trang cũ sai — chính xác là lỗi đã phải revert trong phiên v4.17.


## Skill 45 — Biến một snippet toán Q14 thành module lõi (thay ba bảng chép tay)

Áp dụng khi một kit/tài liệu đính kèm có sẵn toán số nguyên (sin/cos, isqrt, ma
trận) mà repo đang tự dựng lại ở nhiều nơi. `VxpFixedQ14` (v4.18) là kết quả: ba
bảng sin chép tay — SpinCube3D 256 mục lúc chạy, Soft3DShowcase 1024 mục, kit
`vxp_q14.h` header-only — gộp thành một bảng `.rodata` 512 byte sau API C.

### Công thức

1. **Đếm bản sao trước khi viết API.** Ba bản sao không chỉ là code trùng: bản
   header-only là `static int16_t` nên tốn 512 byte **RAM ghi được** cho mỗi
   translation unit. Ghi con số đó vào header để lý do tồn tại của module kiểm
   chứng được, không phải cảm giác.
2. **Sinh bảng bằng tool đã commit, đo bằng libm.** `tools/generate_q14_table.py`
   dựng 256 mục từ chuỗi Taylor năm số hạng trên `[0, pi/4]` rồi áp đối xứng; test
   C++ dựng lại độc lập và so từng mục. Sai số phải đo cả **mục** lẫn **đường nội
   suy** vì runtime chỉ dùng đường nội suy: 0,76/16384 và 2,30/16384
   (`reports/q14-fixed-point/summary.json`).
3. **Đo cả biến thể bị loại.** Bản ba số hạng của kit: 47,89/16384 và **bốn mục
   bằng 16384 liên tiếp** ở đỉnh — vật quay qua 90° đứng hình. Gate dựng lại bản
   ba số hạng và bắt nó vượt ngưỡng, nên không thể "sửa" test bằng cách quay lại
   ba số hạng.
4. **Làm tròn là floor trên delta có dấu.** `s0 + ((s1-s0)*frac >> 8)`; truncate
   về 0 làm đường cong nhảy lùi một đơn vị khi delta đổi dấu và mất đơn điệu.
   Test quét **mọi** góc 0..65535, không lấy mẫu.
5. **API phải biên dịch được bằng C99.** Header `extern "C"`, macro `VXPE_Q14_DEG`
   là hằng số biểu thức (`static const uint16_t tilt = VXPE_Q14_DEG(23);` ở file
   scope), mảng ma trận trên stack. Gate `vxpe_q14_c_api.c` biên dịch bằng C, không
   phải C++.
6. **`isqrt` dùng restoring digit-pair**: không chia, không float, không trung gian
   64 bit; là cùng thuật toán bốn module khác đang giữ bản riêng.
7. **Ma trận: alias-safe và trung thực về helper.** Tích từng hàng ghi vào mảng
   cục bộ trước khi copy ra `out` (mẫu post-multiply tại chỗ sẽ đọc phần tử đã bị
   ghi đè). Cộng 64 bit vì ma trận có scale; ở `-Os` GCC hạ xuống `__aeabi_lmul`
   — helper **số nguyên**, một lần gọi mỗi hàng mỗi ma trận. Comment cũ nói "không
   kéo helper nào" và đã sai; sửa comment, đừng sửa gate thành lời nói dối.
8. **Biên của `apply` là hợp đồng, không phải gợi ý.** Ba số hạng `16384*|v|` phải
   vừa int32 → `|v| <= 40960`; vượt thì dùng `mat3_mul` (nhân rộng). Ghi vào header
   và kiểm bằng test.
9. **Handedness phải khớp mẫu đang có**, và được pin bằng góc cardinal:
   `rot_y(90)` ánh xạ `(1000,0,0) → (0,0,-1000)`, khớp SpinCube3D/VxpSoft3D.

### Gate

```text
cmake --build <host-tests> --target vxpe_q14_regression vxpe_q14_c_api
ctest -R vxpe_q14
arm-none-eabi-nm -u <sample>/main.c.obj | grep __aeabi_f   # phải rỗng
python reports/harness_arm_core_gate.py              # 12/12, .rodata 512, flt=0
python reports/harness_fixed_point_lab.py
```

Số đã đo (2026-10-28): hai gate exit 0; sai số mục 0,76/16384, nội suy
2,30/16384, biến thể ba số hạng 48,74/16384; `|m·mᵀ − I|` tệ nhất **4/16384**,
length drift **1** đơn vị; `main.c.obj` của FixedPointLab chỉ có
`__aeabi_idiv/idivmod/uidiv/uidivmod` + hai helper switch Thumb, không `__aeabi_f*`;
`.vxp` 66.579 byte.

### Bẫy đã trả giá

- **"Không kéo libgcc" là một khẳng định phải đo bằng `nm -u`.** Ở `-O3` có thể ra
  `smull`, ở `-Os` ra `__aeabi_lmul`; cùng nguồn, khác cờ, khác kết luận. Comment
  trong header đã sai đúng kiểu này.
- **Đừng "tối ưu" 64 bit thành int32 để tránh helper** nếu API cho phép ma trận có
  scale: tổng ba tích vượt int32 ngay. Muốn bỏ 64 bit thì phải thu hẹp hợp đồng
  trước, rồi mới sửa code.
- **Header-only không miễn phí:** mỗi TU nhận một bảng `static` 512 byte **ghi
  được**; `.rodata` của module mới là 512 byte tổng cộng.
- **Bảng sinh tay sẽ lệch mà không ai biết**: phải có tool sinh + digest trong
  report, và test dựng lại bằng thuật toán thứ hai.

## Skill 46 — Chứng minh một pass đồ họa mới bằng fixture tĩnh và gate frame-hash

Áp dụng khi thêm một đường vẽ mới (ánh sáng từng pixel, renderer, hiệu ứng) và
cần chứng minh nó thật sự chạy trên máy, không chỉ biên dịch. FixedPointLab
(v4.18) là ví dụ đầy đủ: `reports/harness_fixed_point_lab.py` +
`examples/FixedPointLab/tests/frame_hashes.json`.

### Công thức

1. **Đưa chân lý lên màn hình.** Selfcheck chạy lúc start, kết quả là mask bit in
   ngay trên khung (`CHK 0000`; bit sin/cos/cardinal/isqrt/mat/table/text). Ảnh
   hash được vì thế tự mang bằng chứng số học của nó.
2. **Tách LIVE và CARD.** LIVE in tick/FPS và tự động quay — chỉ dùng để xem bằng
   mắt. CARD cố định pose + đèn, **không in tick, không in FPS** ở bất kỳ đâu; đó
   là khung được hash.
3. **Mỗi tầng có một phép thay identity.** Phím 1..4 thay lần lượt ma trận, ánh
   sáng, specular, cả pass bằng đường vẽ khác (cùng code path, khác dữ liệu), tạo
   bốn ảnh "off". Nếu một tầng là code chết, ảnh off của nó bằng ảnh card.
4. **Năm khung phải đôi một khác nhau**, không chỉ khác card: hai tầng cùng chết
   sẽ cho hai ảnh trùng nhau và gate phải bắt được.
5. **Khung LIVE không làm golden.** Thay vào đó hash **dải cảnh không có chữ**
   (ở đây y 30..236) bằng parser BMP stdlib (24-bpp, hàng bottom-up) — nếu chỉ
   tick đổi mà quả cầu đứng yên, digest dải cảnh không đổi và gate đỏ.
6. **Hợp đồng pen bằng hash:** một tap lên đúng đối tượng phải bằng ảnh của phím
   tương ứng; tap thứ hai phục hồi đúng ảnh card. Sai toạ độ/pen gửi hai lần đều
   lộ ra.
7. **Chứng minh độ nhạy bằng đột biến, trước khi tin gate.** Đổi một hằng số của
   primitive (`AMBIENT` 30 → 34), build lại, gate phải đỏ **đúng** những khung
   chứa pass (card, off-1, off-3, tap-back, again) và **không** đỏ các khung không
   chứa (off-2 đèn phẳng, off-4 pass tắt). Rồi khôi phục và chạy xanh lại.
8. **Đếm điểm ảnh đổi theo vùng**, đừng chỉ nhìn hash: identity rotation 17.916,
   đèn phẳng 24.680, specular 396, pass tắt 25.572 điểm thuộc dải cảnh. Con số này
   biến "có vẻ ổn" thành "tầng này phủ đúng chừng ấy pixel".
9. **Nhìn ảnh thật**: contact sheet + crop zoom cho từng tầng; harness `--shots`
   ghi PNG và sheet, và mọi số trong docs trích đúng tệp đã sinh ra nó.
10. **Nối vào `run_windows.bat test`** để fixture không bị bỏ quên.

### Gate

```text
python reports/harness_fixed_point_lab.py            # build ARM + VXPTest + 8 golden
python reports/harness_fixed_point_lab.py --update   # chỉ sau thay đổi có chủ ý
python reports/harness_fixed_point_lab.py --shots    # PNG + contact sheet
```

Số đã đo (2026-10-28): boot `state=Stopped frames=97` trong 34,0 s, không
`loadError`; LIVE 15–16 FPS; card `6353cf2b…`, bốn off `b9cf86e5… / 0de9ec7f… /
179ddfde… / 526c12d9…`; `card-tap4 == card-off-4`, `card-tap-back == card`,
`card-again == card`; đột biến đỏ đúng 5 khung, khôi phục xanh (`PASS_ALL`).

### Bẫy đã trả giá

- **Hash khung có tick/FPS thì gate chỉ chứng minh đồng hồ chạy.** LIVE phải bị
  loại khỏi golden và được kiểm bằng digest vùng cảnh.
- **Hai tầng "tắt" có thể cho cùng một ảnh** (ví dụ cùng trả về nền) — vì thế phép
  thay identity phải giữ nguyên đường vẽ, chỉ đổi dữ liệu, và gate phải so đôi một.
- **Đếm pixel ở cả màn hình làm nhiễu phép đo tầng:** chữ số trên header đổi độ
  rộng (font UI không đều) nên off-3 lệch 859 điểm toàn khung nhưng chỉ 396 điểm
  thuộc cảnh; hãy cắt vùng trước khi kết luận.
- **Toạ độ tap là toạ độ native 240×320**, không phải toạ độ buffer low-res đã phóng
  2×; tap sai nửa hệ sẽ trượt mục tiêu mà vẫn "có sự kiện".
- **`--update` sau khi sửa code là che lỗi, không phải sửa lỗi.** Chỉ update khi
  thay đổi hình ảnh là chủ ý; còn lại phải để gate đỏ và đọc danh sách khung fail.

## Skill 47 — Dựng một lab nhiều module trên một màn, mỗi module tắt được bằng identity

Áp dụng khi vừa port một họ module (blend, dither, tone, outline, recolour, anim)
và cần **một** mẫu chứng minh tất cả chạy trên máy. PixeloramaLab (v4.18, App ID
`9821907`) là ví dụ: `reports/harness_pixelorama_lab.py` +
`examples/PixeloramaLab/tests/frame_hashes.json`.

### Công thức

1. **Một màn = sáu panel cùng cỡ**, ở đây 116×96 tại x 2/122, y 16/114/212, mỗi
   panel stage 112×82. Mỗi panel chạy một module ở option canonical, nên một khung
   chụp chứng minh cả sáu cùng lúc thay vì sáu mẫu rời.
2. **LIVE và CARD tách hẳn.** LIVE: panel 0 chạy module đang focus, panel 1 quét
   toàn bộ option, readout in luật + mask selfcheck. CARD: cả sáu ở canonical,
   **không tick, không cursor animation** (frame F cố định 5), không vẽ panel quét.
3. **Identity phải là dữ liệu khác trên cùng đường vẽ, không phải panel trống:**
   phím 1..6 thay lần lượt bằng COPY/255, fill phẳng, strip thô, body không
   ring/shadow, plane+palette chép nguyên, một frame đóng băng. Ảnh off vì thế
   chứng minh primitive có mặt, không chỉ chứng minh panel được vẽ.
4. **Readout tự giải thích ảnh:** mỗi module in tên lời gọi, dòng "identity: ...",
   luật số học bốn dòng, và `selfcheck XXXX OK`. Sai số học hiện trên khung, không
   nằm trong log.
5. **Fixture đòi ít nhất bốn đẳng thức:** `card == card-again` (tái nhập),
   `card-tapA == card-off-1` (một tap = một toggle), `card-tap-back == card`
   (không nhân đôi sự kiện), bảy ảnh card/off đôi một khác nhau.
6. **Đo diện tích đổi theo từng identity** trên cả khung (A 1.472 · B 4.224 ·
   C 4.022 · D 1.194 · E 3.254 · F 1.175 điểm) và nói rõ nó gồm cả caption của
   panel; con số này chứng minh "module chạm đúng khối pixel", không phải "phủ
   đúng vùng primitive".
7. **Đột biến phải vượt ngưỡng lượng tử.** `BLEND_COVERAGE` 176 → 128 làm đỏ 9/11
   khung (mọi khung có panel A; `card-off-1` xanh vì khung đó chính là identity
   của A). 176 → 172 vẫn xanh: 4/255 không vượt thang Bayer 4×4 (bước 17/255) và
   không đổi làm tròn RGB565. Đây là **độ phân giải của gate**, không phải lỗi.
8. **Selfcheck sáu bit** trên readout: tag, pattern tự soạn, index-plane == bản mở
   rộng 565, `vxpe_pal_index` trả đúng index của chính nó, outline kernel (kể cả
   ca từ chối size lạ), và text width đo bằng `vxpe_font_measure` trước khi vẽ.
9. **Gate vào `run_windows.bat test`**, `--update` chỉ sau thay đổi hình ảnh có
   chủ ý, `--shots` giữ PNG + contact sheet 4 cột để soi bằng mắt.

### Gate

```text
python reports/harness_pixelorama_lab.py            # build ARM + VXPTest + 11 golden
python reports/harness_pixelorama_lab.py --update   # chỉ sau thay đổi có chủ ý
python reports/harness_pixelorama_lab.py --shots    # PNG + contact sheet
```

Số đã đo (2026-10-28): `.vxp` 121.619 byte, boot `state=Stopped frames=65` trong
34,083 s (63–67 giữa các lần), 11 golden / 7 khung card đôi một khác nhau; asset
sinh 12 frame 24×24 + strip 96×32 + layer 64×48 (`assets_lab.h` 210.225 byte);
đột biến coverage 128 đỏ 9/11, khôi phục xanh (`PASS_ALL`).

### Bẫy đã trả giá

- **Đột biến nhỏ hơn một bậc lượng tử sẽ xanh** — đừng kết luận gate hỏng và đừng
  "sửa" gate; hãy chọn đột biến vượt thang (17/255 của Bayer 4×4, hoặc một bậc
  RGB565) rồi mới tin kết quả.
- **Khung identity của chính module bị đột biến phải xanh** (ở đây `card-off-1`
  khi đổi `BLEND_COVERAGE`). Nếu nó cũng đỏ thì phép thay identity đang đi qua
  primitive đó — tức identity không còn là identity.
- **Font UI 5×7 không đều advance** (3–5 px mỗi glyph), chữ thường `p` ở 1× trông
  như `P`; đừng "sửa" glyph vì ảnh chụp mờ. Đo bằng `vxpe_font_measure` (selfcheck
  bit TEXT) và crop zoom khi cần đọc.
- **Panel nào cũng có caption và chip**, nên đếm điểm đổi cả khung không quy được
  về riêng primitive; muốn phép đo theo vùng thì cắt stage trước.
- **`--update` che lỗi:** golden chỉ được ghi lại khi thay đổi hình ảnh là chủ ý,
  và commit phải kèm lý do trong changelog.

## Skill 48 — Bọc một API nền tảng "chỉ đúng lúc" thành module lõi dùng chung

Áp dụng khi mọi game phải gọi cùng một API MRE nhưng luật gọi rất dễ sai
(`vm_switch_power_saving_mode` là ví dụ: chỉ có hiệu lực khi app ở foreground,
phải trả `turn_on_mode` trước khi mất foreground, không được gọi mỗi frame).
Module `platforms/VxpPower.h` (v4.19) là khuôn mẫu.

### Công thức

1. **Tách phần tính toán khỏi API nền tảng bằng hook.** `vxpe_power_set_hooks()`
   cho test host thay `set_mode`/`get_ms`; bản ARM dùng
   `vm_switch_power_saving_mode`/`vm_get_tick_count` khi có
   `COREMRE_PLATFORM_MRE`, bản host là no-op. Nhờ vậy cùng một file `.cpp` chạy
   trong `vxpgdx_test_runtime` mà không cần MRE SDK.
2. **Một hàm `apply()` duy nhất, idempotent.** Mọi sự kiện đều đổi state rồi gọi
   `apply(now)`; chỉ gọi API khi `want != applied`. Test đếm số lần gọi thay vì
   tin vào ảnh chụp.
3. **Gửi lại sau khi quay lại foreground.** `ACTIVE` sau `INACTIVE` đặt
   `applied = unknown` để lần kế tiếp luôn gửi, vì nền tảng có thể đã tự đổi mode
   khi app bị ẩn.
4. **Thứ tự sự kiện là hợp đồng, không phải chi tiết.** `INACTIVE`/`QUIT` phải
   được chuyển vào module **trước** khi xóa layer/timer; API trả mode cần app còn
   foreground. Ghi rõ trong header và trong checklist của README.
5. **So sánh thời gian bằng phép trừ unsigned** để đúng khi `vm_get_tick_count`
   tràn 32-bit (~49 ngày). Test wrap: `last=0xFFFFFF00`, mốc `0x100/0x200` chưa
   nhả, `0x300` nhả.
6. **Tách quyền sở hữu persistence.** Module chỉ giữ `pref_keep_on` trong RAM và
   báo thay đổi qua callback; game tự lưu (template dùng `vxpe_cache_save`).
   IDE ghi default vào `src/vxp_power_config.h` (seed, không bị template ghi đè).
7. **Emulator phải mô phỏng luật thật.** VXPEmu ghi mọi lần gọi vào `mkemu.log`
   (module `Power`), mô phỏng timeout 15 giây khi power saving bật, gửi
   `VM_MSG_QUIT` trước khi xóa app và cảnh báo nếu app thoát khi vẫn keep-on.
8. **Bằng chứng runtime phải có cả ảnh lẫn log.** Pip góc phải đổi xanh/xám
   (`reports/power-verify/power-*.png`, hash khác nhau) và log đọc được đúng chuỗi
   `turn_off_mode -> turn_on_mode -> ...`; ảnh một mình không chứng minh API chạy.
9. **Hai mẫu dùng chung một module, không copy code.** `template_blank` (C, có
   persistence + idle limit) và `examples/MiniFarmDemo` (C++, timer vẽ liên tục,
   LSK toggle, pip vẽ sau Scene2D) đều gọi đúng bảy bước trên; đổi module thì cả
   hai cùng đổi.

### Gate

```text
ctest -R vxpe_power            # vxpe_power_runtime + vxpe_power_c_api
python tools/pack_core.py      # đóng gói lại core sau khi thêm src
python tools/verify_core.py packaging/coremre/2.0.0
```

Số đã đo (2026-12-06): 2/2 host test pass; ARM `.vxp` 371.299 byte từ dự án sinh
bởi template 2.1.0; log VXPEmu: CREATE `turn_off_mode` 21:08:06.557, LSK
`turn_on_mode` 21:08:08.332, LSK `turn_off_mode` 21:08:09.480, QUIT
`turn_on_mode` 21:08:10.662 + "app closed with the platform display timeout
active"; idle 30 s nhả ở 21:12:31.305 rồi phím UP bật lại 21:12:37.109.
`examples/MiniFarmDemo` build ARM xong với core đóng gói; log
`reports/power-verify/mini-farm/power-log.txt`: CREATE 21:52:51.496
`turn_off_mode`, LSK 21:52:54.397 `turn_on_mode`, LSK 21:52:55.531
`turn_off_mode`, RSK/QUIT 21:52:56.820 `turn_on_mode` + close check.

### Bẫy đã trả giá

- **App không nhận `VM_MSG_QUIT` thì không bao giờ trả `turn_on_mode`.** Trước
  bản này VXPEmu chỉ gửi CREATE/PAINT rồi xóa app; muốn kiểm chứng "thoát là trả
  mode" phải sửa emulator gửi QUIT (kèm cảnh báo khi app quên), không chỉ sửa app.
- **`FindWindow` với lớp `$null` trong PowerShell có thể marshal thành chuỗi
  rỗng** và không tìm thấy cửa sổ; poll `Process.MainWindowHandle` sau
  `Refresh()` như script cũ. `Start-Process -ArgumentList` nối chuỗi thô: truyền
  **một** chuỗi đã quote cho đường dẫn có dấu cách.
- **Con emulator thừa kế stdout của pipeline** làm `tail` treo dù script đã xong;
  dùng `Start-Process -RedirectStandardOutput/-Error` để cắt handle.
- **PrintWindow có thể chậm vài giây sau một khoảng idle dài**, trả khung cũ —
  grab lặp lại 2 giây một lần rồi mới kết luận pip không đổi (đã gặp: ảnh
  `idle-rearmed` xám trong khi log đã `turn_off_mode`; grab lại thì xanh).
- **Chế độ design của template vẽ đè toàn màn bằng component Background**, nên
  pip phải được vẽ trong cả `draw_design` lẫn `draw_default`; nếu không, mọi ảnh
  chụp giống nhau và tưởng app đứng.
- **Cửa sổ `--screen-only` của guest vẽ liên tục có thể trả mãi khung đầu tiên**
  cho `PrintWindow` lẫn `CopyFromScreen` khi tiến trình không phải foreground
  tương tác (đã thử flag 0/2, `RedrawWindow`, click kích hoạt: ảnh vẫn trùng hash
  qua nhiều phiên). Đừng suy ra pip sai; với mẫu đó chỉ trích `mkemu.log`, và ghi
  rõ trong tài liệu là không có ảnh. Template tĩnh-redraw theo input thì chụp
  được bình thường.

---

## Skill 49 — Lớp hình ảnh life-sim: một module, ba nhóm, mỗi nhóm tắt được bằng identity

Áp dụng khi làm câu cá / nấu ăn / nông trại trên MRE: ba cảnh này cần cùng một
bộ tín hiệu thị giác (mặt nước + phao, một đồng hồ cây lớn, lửa/hơi/độ chín) mà
game nào cũng tự vẽ lại. Module `graphics/VxpHomestead2D.h` (v4.20) gom chúng
thành một lớp C99, không cấp phát, không giữ state game.

### Công thức

1. **Một module cho cả ba nhóm, state do caller giữ.** Hàm chỉ nhận `fb`, thời
   gian, `elapsed_ms`, `doneness`, màu. Không có singleton, không đọc
   `vm_get_tick_count()`; nhờ vậy host test và CARD fixture dùng đúng một đường
   vẽ.
2. **Mặt nước phải dùng chung một hàm sóng cho band và phao.**
   `vxpe2d_water_float_y(base, x, t, wl, amp)` phải bằng
   `base + vxpe2d_water_wave_y(...)`; nếu phao tự tính sóng riêng, phao sẽ lơ
   lửng. Giới hạn biên `[-amp, amp]` là hợp đồng test.
3. **Một đồng hồ cây cho mesh, countdown và nút thu hoạch.** `VxpeGrowClock`
   chỉ tăng tốc phần sau `watered_at` bằng 5/4, nên tiến độ liên tục tại điểm
   tưới: chu kỳ 55 s, tưới ở 15 s thì 47 s chín; 46.999 s chưa chín (254), 47 s
   đúng 255, không tưới ở 47 s chỉ 217.
4. **Tín hiệu cây gồm bốn thứ tách biệt.** `grow_stage()` chọn số mầm,
   `grow_tint(progress, seed)` tạo màu theo ô nhưng lặp lại được,
   `grow_wet_flash()` làm sheen 1,5 s sau tưới, `grow_ripe_pulse()` chỉ chạy khi
   `progress >= 240`.
5. **Nhiệt dùng ba lớp + một lerp.** Flame vẽ từng hàng với taper + Q14
   flicker/sway ở alpha `i/2`, `3i/4`, `i`; steam là ba đĩa trôi; nâu hoá là
   `heat_brown(raw, cooked, t)`; cung tiến độ bắt đầu 12 giờ và chạy theo chiều
   kim đồng hồ.
6. **Mẫu một màn ba vùng, CARD không có text động.** `examples/HomesteadFX`
   (240x320, C99, App ID 9821914) chia pond / beds / fire. LIVE in tick,
   growth, doneness, FPS **chỉ trong header 30 px**; CARD cố định t=1200 ms,
   elapsed=6000 ms, doneness=150. Hash vùng scene y 30..320, không hash header.
7. **Mỗi nhóm có frame identity riêng.** Phím 1..3 thay một nhóm bằng bản phẳng
   (1 pond phẳng, 2 bed phẳng, 3 không lửa/hơi/cung), 0 xoá hết. Pen tap trong
   pond phải bằng đúng phím 1; so cả hash lẫn digest vùng scene để một nhóm
   không thể "đạt" chỉ nhờ nhãn header đổi.
8. **Gate phải chứng minh hash còn cắn.** Đổi một số trong primitive
   (`time_ms * 32u` -> `33u`), build lại, chạy harness và thấy fixture đỏ; sau
   đó khôi phục. Frame identity phẳng của pond sẽ vẫn xanh vì nó không lấy sóng
   — đó là biên đúng của test, không phải lỗi.

### Gate

```text
cd engine/coremre/build-hosttests
ctest -R vxpe_homestead --output-on-failure     # runtime + c_api
python reports/harness_homestead_fx.py          # ARM + VXPTest + goldens
python tools/pack_core.py
python tools/verify_core.py packaging/coremre/2.0.0
```

Số đã đo (2026-12-06): host 2/2 pass trong 0,07 s; ARM `.vxp` 55.279 byte;
VXPTest boot `state=Stopped frames=109`; 7 golden (card, 3 off, tap1,
tap-back, again); card == card-again và tap-back == card; tap1 == off-1. Mutation
32u -> 33u build ra `.vxp` cùng kích thước 55.279 byte, card golden
`caa102c8...f943` thành actual `cfd625e7...c14a9`, kéo theo off-2/off-3/
tap-back/again; log ở `reports/homestead_fx/mutation_wave.txt`.

### Bẫy đã trả giá

- **Text động nằm trong vùng hash làm fixture luôn đỏ.** Tick/FPS/doneness phải
  ở header hoặc strip ngoài vùng hash; CARD phải bỏ hẳn text thời gian, không
  chỉ đặt về 0.
- **Đừng suy ra "chưa tưới" từ một frame LIVE.** Boot VXPTest mất vài giây nên
  elapsed có thể đã qua mốc 5 s; muốn kiểm tra sheen phải dùng CARD với
  elapsed cố định (6000 ms, tuổi sheen 1000 ms), không dựa vào thời điểm chụp.
- **`grow_wet_flash` phủ checkerboard lên cả đất và mầm.** Ở alpha 60/180 nó
  đổi màu đất thành xanh-teal; nếu muốn thấy rõ mầm trong fixture, chọn tuổi
  sheen nhỏ hoặc chấp nhận lớp phủ và kiểm tra bằng màu vùng, đừng đoán bằng mắt
  trên ảnh thu nhỏ.
- **CARD phải đóng băng cả ba đầu vào.** Chỉ đóng băng thời gian mà quên growth
  hoặc doneness thì card-again sẽ khác card; fixture cần t, elapsed, doneness
  cùng hằng số.
- **Pen một lần phải bằng đúng một phím.** Nếu `handle_penevt` nhận cả TAP và
  RELEASE/MOVE, tap sẽ lật hai lần; chỉ xử lý `VM_PEN_EVENT_TAP` và kiểm tra
  `tap1 == card-off-1`.
- **Thiếu file test mới làm configure đỏ ngay.** Khi thêm target vào
  `engine/coremre/tests/CMakeLists.txt`, phải tạo cả `.cpp` (gate runtime) và
  `.c` (C99 gate); `LINKER_LANGUAGE CXX` cho file C vì test lib là C++.
