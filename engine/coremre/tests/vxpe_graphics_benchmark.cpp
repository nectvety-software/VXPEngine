#include "graphics/VxpScene25D.h"
#include "graphics/VxpToon3D.h"
#include "graphics/VxpRender2D.h"
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpSubpix2D.h"
#include "graphics/VxpBlend2D.h"
#include "graphics/VxpDitherPattern.h"
#include "graphics/VxpToneMap2D.h"
#include "graphics/VxpOutline2D.h"
#include "graphics/VxpReplace2D.h"
#include "graphics/VxpAnim2D.h"
#include "action2d/VxpTilemap2D.h"
#include "action2d/VxpCamera2D.h"
#include "action2d/VxpBody2D.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <filesystem>

namespace {
using Clock = std::chrono::steady_clock;
static uint16_t pixels25[240 * 320];
static uint16_t pixels3d[240 * 320];
static uint16_t depth3d[240 * 320];
static uint16_t spritePixels[16 * 24];
static uint8_t spriteAlpha[16 * 24];
static uint16_t exactImage[240 * 320];
static uint16_t floorTex[8*8],glassTex[8*8],waterTex[8*8],roofTex[8*8];
static VxpeSpriteA8 floorSprite{},glassSprite{},waterSprite{},roofSprite{};
static int width=240,height=320;
static const int16_t SIN_Q14[32]={0,3196,6270,9102,11585,13623,15137,16069,16384,16069,15137,13623,11585,9102,6270,3196,0,-3196,-6270,-9102,-11585,-13623,-15137,-16069,-16384,-16069,-15137,-13623,-11585,-9102,-6270,-3196};
static const int16_t COS_Q14[32]={16384,16069,15137,13623,11585,9102,6270,3196,0,-3196,-6270,-9102,-11585,-13623,-15137,-16069,-16384,-16069,-15137,-13623,-11585,-9102,-6270,-3196,0,3196,6270,9102,11585,13623,15137,16069};
static int animationPhase=0;

static void write_ppm(const char* path,const uint16_t* pixels,int w,int h){
    FILE* f=std::fopen(path,"wb");if(!f)return;
    std::fprintf(f,"P6\n%d %d\n255\n",w,h);
    for(int i=0;i<w*h;++i){uint16_t p=pixels[i];uint8_t rgb[3]={
        (uint8_t)(((p>>11)&31)*255/31),(uint8_t)(((p>>5)&63)*255/63),(uint8_t)((p&31)*255/31)};
        std::fwrite(rgb,1,3,f);}
    std::fclose(f);
}
static uint64_t checksum(const uint16_t* p,int n){uint64_t h=1469598103934665603ull;for(int i=0;i<n;++i)h=(h^p[i])*1099511628211ull;return h;}
static void init_sprite(){
    std::memset(spritePixels,0,sizeof(spritePixels));std::memset(spriteAlpha,0,sizeof(spriteAlpha));
    for(int y=0;y<24;++y)for(int x=0;x<16;++x){
        bool leaf=(y<15&&x>=2&&x<=13&&((x+y)%5!=0));
        bool trunk=(y>=11&&y<23&&x>=7&&x<=9);
        int i=y*16+x;if(leaf||trunk){spritePixels[i]=trunk?0x9B2A:((x+y)%3?0x46C8:0x6F4A);spriteAlpha[i]=255;}
    }
}
static uint16_t rgb565(int r,int g,int b){return vxpe2d_rgb565((uint8_t)r,(uint8_t)g,(uint8_t)b);}
static void init_textures(){
    for(int y=0;y<8;++y)for(int x=0;x<8;++x){int i=y*8+x;
        floorTex[i]=((x/2+y/2)&1)?rgb565(173,145,111):rgb565(126,111,104);
        glassTex[i]=((x+y)&3)?rgb565(54,157,185):rgb565(147,220,225);
        roofTex[i]=(y==0||y==7||x==0||x==7)?rgb565(230,194,117):((x+y)&1)?rgb565(105,188,213):rgb565(76,150,183);
        int wave=(y+(x/2))&7;waterTex[i]=(wave==0||wave==1)?rgb565(191,247,225):((x+y)&1)?rgb565(36,174,190):rgb565(22,128,166);
    }
    floorSprite={floorTex,0,8,8,8,8,1};glassSprite={glassTex,0,8,8,8,8,1};
    waterSprite={waterTex,0,8,8,8,8,1};roofSprite={roofTex,0,8,8,8,8,1};
}
static void render25d(){
    for(int y=0;y<height;++y){uint16_t c=y<height*3/10?rgb565(111,193,217):(y<height*38/100?rgb565(175,222,210):rgb565(85,74,78));for(int x=0;x<width;++x)pixels25[y*width+x]=c;}
    VxpePlane25D floor{};floor.src={0,0,8,8};floor.center_x=(int16_t)(width/2);floor.top_y=(int16_t)(height*34/100);floor.bottom_y=(int16_t)height;
    floor.top_width=(uint16_t)(width*2/3);floor.bottom_width=(uint16_t)(width*3/2);floor.tint565=0xFFFF;floor.alpha=255;floor.blend=VXPE_BLEND_COPY;
    vxpe25d_draw_plane(pixels25,width,height,&floorSprite,&floor);
    VxpeCamera25D cam;vxpe25d_camera_init(&cam,width,height,height*3/10,width*164/240);cam.world_y=44;cam.fog_strength=80;
    cam.world_x=SIN_Q14[(animationPhase/2)&31]*8/16384;cam.world_z=animationPhase*3;
    cam.sin_yaw_q14=(int16_t)(SIN_Q14[(animationPhase/2)&31]/10);cam.cos_yaw_q14=16384;
    VxpeSpriteA8 sprite={spritePixels,spriteAlpha,16,24,16,16,0};
    for(int i=47;i>=0;--i){int row=i/8,col=i%8;int z=76+row*58,x=(col-4)*68+(row%2)*28;
        vxpe25d_draw_ground_shadow(pixels25,width,height,&cam,x,z,13,4,0x2104,128,VXPE_BLEND_ALPHA);
        VxpeBillboard25D b{};b.src={0,0,16,24};b.world_x=x;b.world_y=0;b.world_z=z;
        b.world_w=22;b.world_h=34;b.pivot_x_q8=128;b.pivot_y_q8=256;b.tint565=0xFFFF;b.alpha=255;b.blend=VXPE_BLEND_ALPHA;
        vxpe25d_draw_billboard(pixels25,width,height,&cam,&sprite,&b);
    }
}
static VxpeSpriteA8 treeSprite{spritePixels,spriteAlpha,16,24,16,16,0};
static VxpeBillboardBatch25D gameBatch;
// A drivable 2.5D scene: camera-anchored tiled ground plus 48 depth-sorted
// billboard trees with projected shadows, pushed in random order every frame.
static void render25d_game(){
    VxpeCamera25D cam;vxpe25d_camera_init(&cam,width,height,height*3/10,width*164/240);
    cam.world_y=44;cam.fog_strength=80;
    cam.world_x=SIN_Q14[(animationPhase/2)&31]*8/16384;cam.world_z=animationPhase*6;
    cam.sin_yaw_q14=(int16_t)(SIN_Q14[(animationPhase/2)&31]/10);cam.cos_yaw_q14=16384;
    for(int y=0;y<height;++y){uint16_t c=y<height*3/10?rgb565(111,193,217):rgb565(175,222,210);for(int x=0;x<width;++x)pixels25[y*width+x]=c;}
    VxpeGround25D ground{};ground.src={0,0,8,8};ground.tile_w=32;ground.tile_h=32;
    ground.tint565=0;ground.alpha=0;ground.blend=VXPE_BLEND_COPY;ground.use_fog=1;
    vxpe25d_draw_ground(pixels25,width,height,&cam,&floorSprite,&ground);
    vxpe25d_batch_init(&gameBatch);
    for(int i=0;i<48;++i){int row=i/8,col=i%8;int z=76+row*58,x=(col-4)*68+(row%2)*28;
        VxpeBatchEntry25D e{};e.sprite=&treeSprite;
        e.billboard.src={0,0,16,24};e.billboard.world_x=x;e.billboard.world_y=0;e.billboard.world_z=z;
        e.billboard.world_w=22;e.billboard.world_h=34;e.billboard.pivot_x_q8=128;e.billboard.pivot_y_q8=256;
        e.billboard.tint565=0xFFFF;e.billboard.alpha=255;e.billboard.blend=VXPE_BLEND_ALPHA;
        e.shadow_radius_x=13;e.shadow_radius_y=4;e.shadow_color565=0x2104;e.shadow_alpha=128;e.shadow_blend=VXPE_BLEND_ALPHA;
        vxpe25d_batch_push(&gameBatch,&e);}
    vxpe25d_batch_flush(&gameBatch,pixels25,width,height,&cam);
}
static void render25d_game_dispatch(){render25d_game();animationPhase=(animationPhase+1)&63;}
static void draw_box(VxpeToonTarget3D* t,const VxpeToonCamera3D* c,int x,int z,int w,int h,int d,const VxpeToonMaterial3D* m){    int x1=x+w,z1=z+d,y1=h;
    VxpeVec3D q[4];
    q[0]={x,0,z};q[1]={x1,0,z};q[2]={x1,y1,z};q[3]={x,y1,z};vxpe_toon3d_quad(t,c,q,m,220);
    q[0]={x,0,z1};q[1]={x,0,z};q[2]={x,y1,z};q[3]={x,y1,z1};vxpe_toon3d_quad(t,c,q,m,175);
    q[0]={x1,0,z};q[1]={x1,0,z1};q[2]={x1,y1,z1};q[3]={x1,y1,z};vxpe_toon3d_quad(t,c,q,m,145);
    q[0]={x,y1,z};q[1]={x1,y1,z};q[2]={x1,y1,z1};q[3]={x,y1,z1};vxpe_toon3d_quad(t,c,q,m,255);
}
static void render3d(int w,int h,bool affine){
    VxpeToonTarget3D target={pixels3d,depth3d,(uint16_t)w,(uint16_t)h};
    VxpeToonCamera3D cam;vxpe_toon3d_camera_init(&cam,w,h);cam.position={0,34,0};cam.horizon_y=(int16_t)(h*2/5);cam.focal_px=(uint16_t)(w*2/3);cam.far_z=1200;
    cam.sin_yaw_q14=3196;cam.cos_yaw_q14=16069;cam.sin_pitch_q14=2600;cam.cos_pitch_q14=16176;
    vxpe_toon3d_clear(&target,0x7DDF);
    VxpeToonMaterial3D mats[4];uint16_t colors[4]={0x9B2A,0x46C8,0xFC69,0x7A6A};
    for(int i=0;i<4;++i){vxpe_toon3d_material_init(&mats[i],colors[i]);mats[i].outline_px=0;mats[i].fog_alpha=0;mats[i].affine_depth=affine?1:0;}
    // A tilted tiled plaza and repeated storefront blocks stress clipping,
    // coverage, perspective depth and overdraw using only the public core API.
    for(int z=16;z<900;z+=48){
        for(int x=-300;x<300;x+=100){VxpeVec3D q[4]={{x,0,z},{x+100,0,z},{x+100,0,z+100},{x,0,z+100}};
            vxpe_toon3d_quad(&target,&cam,q,&mats[((x/100+z/100)&1)?1:2],185);}
    }
    for(int z=80;z<900;z+=100){
        draw_box(&target,&cam,-205,z+14,44,88,42,&mats[0]);
        draw_box(&target,&cam,-68,z+14,44,112,42,&mats[2]);
        draw_box(&target,&cam,75,z+14,44,72,42,&mats[3]);
        draw_box(&target,&cam,178,z+14,34,98,42,&mats[1]);
    }
}
static void textured_quad(VxpeToonTarget3D* target,const VxpeToonCamera3D* camera,
    const VxpeVec3D p[4],const VxpeSpriteA8* texture,int light,int uOffset=0){
    VxpeToonVertex3D v[4];
    for(int i=0;i<4;++i)v[i]={p[i],((i==1||i==2)?7*256:0)+uOffset,((i>=2)?7*256:0)};
    VxpeToonMaterial3D m;vxpe_toon3d_material_init(&m,0xFFFF);m.outline_px=0;m.fog_alpha=0;m.texture_wrap=1;
    vxpe_toon3d_quad_textured(target,camera,v,texture,&m,(uint8_t)light);
}
static void box_face(VxpeToonTarget3D* target,const VxpeToonCamera3D* camera,
    VxpeVec3D a,VxpeVec3D b,VxpeVec3D c,VxpeVec3D d,uint16_t color,int light){
    VxpeToonMaterial3D m;vxpe_toon3d_material_init(&m,color);m.outline_px=0;m.fog_alpha=0;
    VxpeVec3D q[4]={a,b,c,d};vxpe_toon3d_quad(target,camera,q,&m,(uint8_t)light);
}
static void draw_retro_mall(int w,int h,int phase){
    VxpeToonTarget3D target={pixels3d,depth3d,(uint16_t)w,(uint16_t)h};
    VxpeToonCamera3D cam;vxpe_toon3d_camera_init(&cam,w,h);
    cam.position={SIN_Q14[(phase/2)&31]*8/16384,48+SIN_Q14[(phase/4)&31]*2/16384,24+phase*3};
    cam.sin_yaw_q14=(int16_t)(SIN_Q14[(phase/2)&31]/8);cam.cos_yaw_q14=16384;
    cam.sin_pitch_q14=2300;cam.cos_pitch_q14=16221;cam.horizon_y=(int16_t)(h*34/100);cam.focal_px=(uint16_t)(w*7/10);cam.far_z=1150;
    vxpe_toon3d_clear(&target,rgb565(98,181,210));
    VxpeToonMaterial3D floorMaterial;vxpe_toon3d_material_init(&floorMaterial,0xFFFF);floorMaterial.outline_px=0;floorMaterial.fog_alpha=0;floorMaterial.texture_wrap=1;
    // Low-resolution tiled terrazzo; flat per-face values act as baked light.
    for(int z=12;z<1000;z+=90)for(int x=-360;x<360;x+=90){
        VxpeVec3D q[4]={{x,0,z},{x+90,0,z},{x+90,0,z+90},{x,0,z+90}};
        textured_quad(&target,&cam,q,&floorSprite,((x/90+z/90)&1)?205:165);
    }
    // Sky-lit glass ceiling and brass ribs form strong retro perspective lines.
    for(int z=50;z<1000;z+=150){
        VxpeVec3D roof[4]={{-155,132,z},{155,132,z},{155,132,z+144},{-155,132,z+144}};
        textured_quad(&target,&cam,roof,&roofSprite,220);
        box_face(&target,&cam,{-157,127,z},{-151,127,z},{-151,135,z+144},{-157,135,z+144},rgb565(221,177,95),255);
        box_face(&target,&cam,{151,127,z},{157,127,z},{157,135,z+144},{151,135,z+144},rgb565(221,177,95),255);
    }
    // Repeating shop fronts: teal low-res glass, warm baked wall panels.
    for(int z=30;z<1020;z+=150){
        VxpeVec3D leftWall[4]={{-166,0,z},{-166,120,z},{-166,120,z+140},{-166,0,z+140}};
        VxpeVec3D rightWall[4]={{166,0,z},{166,0,z+140},{166,120,z+140},{166,120,z}};
        box_face(&target,&cam,{-170,0,z},{-164,0,z},{-164,120,z+140},{-170,120,z+140},rgb565(143,94,77),210);
        box_face(&target,&cam,{164,0,z},{170,0,z},{170,120,z+140},{164,120,z+140},rgb565(137,93,84),180);
        textured_quad(&target,&cam,leftWall,&glassSprite,220);
        textured_quad(&target,&cam,rightWall,&glassSprite,195);
        // Original abstract signage blocks; static face illumination simulates baked lighting.
        box_face(&target,&cam,{-165,96,z+22},{-164,96,z+22},{-164,108,z+83},{-165,108,z+83},rgb565(243,91,153),255);
        box_face(&target,&cam,{164,96,z+22},{165,96,z+22},{165,108,z+83},{164,108,z+83},rgb565(248,197,103),255);
    }
    // Eight-sided fountain basin with animated 8x8 water and low-poly spout.
    const int fz=185, radius=54;static const int8_t cx[8]={100,70,0,-70,-100,-70,0,70},cz[8]={0,70,100,70,0,-70,-100,-70};
    for(int i=0;i<8;++i){int j=(i+1)&7;VxpeVec3D tri[4]={{0,4,fz},{cx[i]*radius/100,4,fz+cz[i]*radius/100},{cx[j]*radius/100,4,fz+cz[j]*radius/100},{0,12,fz}};
        box_face(&target,&cam,tri[0],tri[1],tri[2],tri[2],rgb565(129,112,91),195);}
    VxpeVec3D water[4]={{-37,11,fz-37},{37,11,fz-37},{37,11,fz+37},{-37,11,fz+37}};
    textured_quad(&target,&cam,water,&waterSprite,225,(phase/3%8)*256);
    box_face(&target,&cam,{-7,12,fz-7},{7,12,fz-7},{7,36,fz+7},{-7,36,fz+7},rgb565(222,190,126),235);
    // Arcade cabinet screens and a pizza counter use original color blocks.
    box_face(&target,&cam,{-93,0,300},{-52,0,300},{-52,70,300},{-93,70,300},rgb565(69,55,83),185);
    VxpeVec3D tv[4]={{-87,29,302},{-58,29,302},{-58,59,302},{-87,59,302}};textured_quad(&target,&cam,tv,&roofSprite,245,(phase/2%8)*256);
    box_face(&target,&cam,{56,0,430},{119,0,430},{119,47,430},{56,47,430},rgb565(202,107,83),220);
    box_face(&target,&cam,{48,47,406},{127,47,406},{127,53,454},{48,53,454},rgb565(238,188,112),240);
    // Aquarium glass and tiny fish oscillate while the camera glides past.
    for(int z=600;z<1000;z+=78){
        VxpeVec3D glass[4]={{-139,8,z},{-139,100,z},{-139,100,z+72},{-139,8,z+72}};textured_quad(&target,&cam,glass,&glassSprite,205);
        int fx=-136+SIN_Q14[(phase+z/20)&31]*9/16384,fy=48+SIN_Q14[(phase+z/35)&31]*4/16384;
        VxpeToonMaterial3D fish;vxpe_toon3d_material_init(&fish,(z&1)?rgb565(255,205,85):rgb565(247,124,173));fish.outline_px=0;fish.fog_alpha=0;
        vxpe_toon3d_triangle(&target,&cam,{fx-9,fy,z+22},{fx+8,fy+4,z+22},{fx+7,fy-4,z+22},&fish,225,0);
        vxpe_toon3d_triangle(&target,&cam,{fx+6,fy,z+22},{fx+13,fy+5,z+22},{fx+13,fy-5,z+22},&fish,175,0);
    }
}
/* --- action2d -------------------------------------------------------------
 * A side-scrolling action frame: two scrolling tile layers, masked character
 * sprites and the per-frame physics of one controlled body plus an enemy
 * patrol pool. Measured here because a handset has to fit all of that inside a
 * 33 ms frame with no FPU, no divide instruction and no heap. */
static const int A2_W = 240, A2_H = 320;
static const int A2_TW = 16, A2_TH = 16;
static const int A2_COLS = 4, A2_ROWS = 2;    /* atlas holds 8 tile cells */
static const int A2_MAPW = 40, A2_MAPH = 25;  /* world 640x400 px */
static const int A2_SPRITES = 7, A2_BW = 12, A2_BH = 22;
/* Deliberately not tile-aligned: mid-scroll is the normal case, and both tile
 * measurements below use this same offset so their geometry is provably equal
 * and the sampler is the only variable. 16 cols x 21 rows = 336 tiles, with
 * partial tiles on the right and bottom edges. */
static const int A2_SCROLL_X = 101, A2_SCROLL_Y = 53;
static uint16_t a2AtlasPx[A2_COLS * A2_TW * A2_ROWS * A2_TH];
static uint16_t a2BackCell[A2_MAPW * A2_MAPH], a2BackFlag[A2_MAPW * A2_MAPH];
static uint16_t a2SolCell[A2_MAPW * A2_MAPH], a2SolFlag[A2_MAPW * A2_MAPH];
static uint16_t a2CharPx[2 * 16 * 24];  /* two 16x24 frames side by side */
static uint8_t a2CharMask[(2 * 16 * 24 + 7) / 8];
static uint16_t a2Fb[A2_W * A2_H];
static VxpeSprite565 a2Atlas{}, a2Char{};
static VxpeTilemap2D a2Back{}, a2Solid{}, a2BackFlat{};
static VxpeCamera2D a2Cam{};
static VxpeBodyTuning2D a2Tune{};
static VxpeBody2D a2Bodies[A2_SPRITES];
static int a2Phase = 0;

static void init_action2d() {
    static const uint8_t cell_rgb[8][3] = {
        {24, 18, 34}, {40, 30, 52}, {58, 44, 28}, {92, 72, 48},
        {120, 104, 72}, {30, 54, 40}, {150, 54, 48}, {196, 164, 96}};
    for (int cell = 0; cell < A2_COLS * A2_ROWS; ++cell) {
        const int cx = (cell % A2_COLS) * A2_TW, cy = (cell / A2_COLS) * A2_TH;
        const uint16_t base = vxpe2d_rgb565(cell_rgb[cell][0], cell_rgb[cell][1], cell_rgb[cell][2]);
        for (int y = 0; y < A2_TH; ++y) {
            for (int x = 0; x < A2_TW; ++x) {
                const bool edge = x == 0 || y == 0 || x == A2_TW - 1 || y == A2_TH - 1;
                const bool seam = x == 1 || y == 1;
                a2AtlasPx[(size_t)(cy + y) * (A2_COLS * A2_TW) + cx + x] =
                    edge ? (uint16_t)(base & 0x7BE7u) : (seam ? (uint16_t)(base | 0x0821u) : base);
            }
        }
    }
    a2Atlas.pixels = a2AtlasPx;
    a2Atlas.mask = nullptr;
    a2Atlas.width = (uint16_t)(A2_COLS * A2_TW);
    a2Atlas.height = (uint16_t)(A2_ROWS * A2_TH);
    a2Atlas.stride = (uint16_t)(A2_COLS * A2_TW);
    a2Atlas.opaque = 1;

    /* Background: a full-screen brick field. Half the tiles carry FLIP_X so the
     * layer is not one uniform cell, which is also what pushes those tiles into
     * the blitter instead of the whole-tile copy. */
    for (int y = 0; y < A2_MAPH; ++y) {
        for (int x = 0; x < A2_MAPW; ++x) {
            const size_t i = (size_t)y * A2_MAPW + (size_t)x;
            a2BackCell[i] = (uint16_t)((x * 3 + y * 5) & 7);
            a2BackFlag[i] = (uint16_t)(((x + y) & 1) ? VXPE_TF_FLIP_X : 0);
        }
    }
    a2Back.cells = a2BackCell; a2Back.flags = a2BackFlag; a2Back.atlas = &a2Atlas;
    a2Back.width = A2_MAPW; a2Back.height = A2_MAPH;
    a2Back.tile_w = A2_TW; a2Back.tile_h = A2_TH;
    a2Back.atlas_cols = A2_COLS; a2Back.oob_blocks = 1;
    /* Same cells, no flag table: the unmasked/untinted copy path. */
    a2BackFlat = a2Back;
    a2BackFlat.flags = nullptr;

    /* Solid layer: a floor band, a one-way ledge and two pillars. Blank cells
     * stay id 0 so the layer only costs the tiles a level really has. */
    for (int y = 0; y < A2_MAPH; ++y) {
        for (int x = 0; x < A2_MAPW; ++x) {
            const size_t i = (size_t)y * A2_MAPW + (size_t)x;
            uint16_t id = 0, flags = 0;
            if (y >= 22) { id = 7; flags = VXPE_TF_SOLID; }
            else if (y >= 17 && x >= 8 && x <= 22) { id = 6; flags = VXPE_TF_ONEWAY; }
            else if ((x == 30 || x == 31) && y >= 12) { id = 5; flags = VXPE_TF_SOLID; }
            if (id && ((x + y) & 1)) flags |= VXPE_TF_FLIP_X;
            a2SolCell[i] = id; a2SolFlag[i] = flags;
        }
    }
    a2Solid.cells = a2SolCell; a2Solid.flags = a2SolFlag; a2Solid.atlas = &a2Atlas;
    a2Solid.width = A2_MAPW; a2Solid.height = A2_MAPH;
    a2Solid.tile_w = A2_TW; a2Solid.tile_h = A2_TH;
    a2Solid.atlas_cols = A2_COLS; a2Solid.oob_blocks = 1;

    /* A 16x24 character in two walk frames, masked: head, cloak and legs with a
     * transparent eye socket, so the blitter cannot take the memcpy branch. */
    std::memset(a2CharMask, 0, sizeof(a2CharMask));
    for (int frame = 0; frame < 2; ++frame) {
        for (int y = 0; y < 24; ++y) {
            for (int x = 0; x < 16; ++x) {
                int visible;
                uint16_t color;
                if (y < 7) { visible = (x >= 5 && x <= 10); color = vxpe2d_rgb565(224, 202, 176); }
                else if (y < 17) { visible = (x >= 3 && x <= 12); color = vxpe2d_rgb565(122, 34, 46); }
                else {
                    const int lead = frame ? (x > 7 ? 1 : 0) : (x < 8 ? 1 : 0);
                    visible = (x >= 4 + lead && x <= 11 - lead);
                    color = vxpe2d_rgb565(48, 44, 66);
                }
                if (visible && y == 2 && x == 6) visible = 0;
                const size_t p = (size_t)y * 32 + (size_t)frame * 16 + (size_t)x;
                a2CharPx[p] = color;
                if (visible) a2CharMask[p >> 3] |= (uint8_t)(0x80u >> (p & 7u));
            }
        }
    }
    a2Char.pixels = a2CharPx; a2Char.mask = a2CharMask;
    a2Char.width = 32; a2Char.height = 24; a2Char.stride = 32; a2Char.opaque = 0;

    vxpe_cam_init(&a2Cam, A2_W, A2_H, A2_MAPW * A2_TW, A2_MAPH * A2_TH);
    vxpe_cam_set_follow_ms(&a2Cam, 90);
    vxpe_cam_set_lookahead(&a2Cam, 24);
    vxpe_body_tuning_default(&a2Tune);
    for (int i = 0; i < A2_SPRITES; ++i) {
        vxpe_body_init(&a2Bodies[i], 40 + i * 28, 22 * A2_TH - A2_BH, A2_BW, A2_BH);
        vxpe_body_settle(&a2Bodies[i], &a2Solid);
    }
}

/* One simulation frame, shared by the full renderer and the physics-only
 * benchmark so both measure the identical amount of work. */
static void step_action2d(uint16_t dt_ms) {
    VxpeBodyIntent2D intent{};
    intent.x = (int8_t)(((a2Phase >> 5) & 1) ? 1 : -1);
    intent.jump = (uint8_t)((a2Phase & 31) == 0 ? 1 : 0);
    intent.jump_held = intent.jump;
    vxpe_body_control(&a2Bodies[0], &a2Solid, &a2Tune, &intent, dt_ms);
    for (int i = 1; i < A2_SPRITES; ++i) {
        a2Bodies[i].vx_q8 = ((i & 1) ? 1 : -1) * (30 + i * 6) * 256;
        vxpe_body_step(&a2Bodies[i], &a2Solid, &a2Tune, dt_ms);
    }
    vxpe_cam_follow(&a2Cam, (int)(a2Bodies[0].x_q8 >> 8), (int)(a2Bodies[0].y_q8 >> 8), dt_ms);
    if ((a2Phase & 15) == 0) vxpe_cam_shake(&a2Cam, 3, 140);
    vxpe_cam_update(&a2Cam, dt_ms);
}

static void render_action2d() {
    std::memset(a2Fb, 0, sizeof(a2Fb));
    const int cx = vxpe_cam_x(&a2Cam), cy = vxpe_cam_y(&a2Cam);
    VxpeTileDraw2D view{};
    vxpe_tile_view(&view, -cx, -cy);
    view.skip_blank = 0;  /* decor covers the whole viewport */
    vxpe_tilemap_draw(a2Fb, A2_W, A2_H, &a2Back, &view);
    vxpe_tile_view(&view, -cx, -cy);  /* solids only, blank cells skipped */
    vxpe_tilemap_draw(a2Fb, A2_W, A2_H, &a2Solid, &view);
    for (int i = 0; i < A2_SPRITES; ++i) {
        const VxpeBody2D* b = &a2Bodies[i];
        const int wx = (int)(b->x_q8 >> 8), wy = (int)(b->y_q8 >> 8);
        if (!vxpe_cam_visible(&a2Cam, wx, wy, A2_BW, A2_BH)) continue;
        VxpeBlit565 op{};
        op.src.x = (int16_t)(((a2Phase >> 4) & 1) * 16);
        op.src.w = 16; op.src.h = 24;
        op.dst_x = (int16_t)(vxpe_cam_to_screen_x(&a2Cam, wx) - 2);
        op.dst_y = (int16_t)(vxpe_cam_to_screen_y(&a2Cam, wy) - 2);
        op.dst_w = 16; op.dst_h = 24;
        op.tint565 = 0xFFFFu; op.alpha = 255u; op.blend = VXPE_BLEND_COPY;
        op.flip_x = (uint8_t)(b->facing ? 0 : 1);
        vxpe2d_blit(a2Fb, A2_W, A2_H, &a2Char, &op);
    }
    step_action2d(33);
    ++a2Phase;
}

/* The three ways to put the same 336 tiles on screen, at one fixed scroll. */
static void render_a2_tiles_copy() {
    std::memset(a2Fb, 0, sizeof(a2Fb));
    VxpeTileDraw2D view{};
    vxpe_tile_view(&view, -A2_SCROLL_X, -A2_SCROLL_Y);
    view.skip_blank = 0;
    vxpe_tilemap_draw(a2Fb, A2_W, A2_H, &a2BackFlat, &view);
}

/* Half the tiles carry FLIP_X, so those go through the general blitter instead
 * of the whole-tile copy - but still 1:1, so the identity branch applies. */
static void render_a2_tiles_flip() {
    std::memset(a2Fb, 0, sizeof(a2Fb));
    VxpeTileDraw2D view{};
    vxpe_tile_view(&view, -A2_SCROLL_X, -A2_SCROLL_Y);
    view.skip_blank = 0;
    vxpe_tilemap_draw(a2Fb, A2_W, A2_H, &a2Back, &view);
}

/* The same visible window forced through the generic sampler: flip_d keeps a
 * 1:1 blit out of the identity branch, so the only difference is the two
 * integer divides per pixel that ARMv5TE has to call __aeabi_uidivmod for.
 * The texels land in swapped axes, which is irrelevant here - the per-pixel
 * work, and only that, is what this number is for. */
static void render_a2_tiles_generic() {
    std::memset(a2Fb, 0, sizeof(a2Fb));
    const int tx0 = A2_SCROLL_X / A2_TW, tx1 = (A2_SCROLL_X + A2_W - 1) / A2_TW;
    const int ty0 = A2_SCROLL_Y / A2_TH, ty1 = (A2_SCROLL_Y + A2_H - 1) / A2_TH;
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            const size_t i = (size_t)ty * A2_MAPW + (size_t)tx;
            const int id = a2BackCell[i], flags = a2BackFlag[i];
            VxpeBlit565 op{};
            op.src.x = (int16_t)((id % A2_COLS) * A2_TW);
            op.src.y = (int16_t)((id / A2_COLS) * A2_TH);
            op.src.w = (int16_t)A2_TW; op.src.h = (int16_t)A2_TH;
            op.dst_x = (int16_t)(tx * A2_TW - A2_SCROLL_X);
            op.dst_y = (int16_t)(ty * A2_TH - A2_SCROLL_Y);
            op.dst_w = (uint16_t)A2_TW; op.dst_h = (uint16_t)A2_TH;
            op.tint565 = 0xFFFFu; op.alpha = 255u; op.blend = VXPE_BLEND_COPY;
            op.flip_x = (uint8_t)((flags & VXPE_TF_FLIP_X) ? 1 : 0);
            op.flip_d = 1;
            vxpe2d_blit(a2Fb, A2_W, A2_H, &a2Atlas, &op);
        }
    }
}

static void simulate_action2d() {
    step_action2d(33);
    ++a2Phase;
}
static double median_ms(void(*render)(),int frames){
    for(int i=0;i<3;++i)render();double samples[9];
    for(int s=0;s<9;++s){auto start=Clock::now();for(int f=0;f<frames;++f)render();auto end=Clock::now();samples[s]=std::chrono::duration<double,std::milli>(end-start).count()/frames;}
    std::sort(samples,samples+9);return samples[4];
}
static bool useAffine;
static void render3d_dispatch(){render3d(width,height,useAffine);}
static void render25d_dispatch(){render25d();animationPhase=(animationPhase+1)&63;}
static void render_retro_dispatch(){draw_retro_mall(width,height,animationPhase++&63);}
static int differing_pixels(const uint16_t* a,const uint16_t* b,int n){int count=0;for(int i=0;i<n;++i)count+=a[i]!=b[i];return count;}

/* --- pixel-art paths ------------------------------------------------------
 *
 * The techniques the Pixel Joint route adds, each measured against the plain
 * path it replaces. Every pair draws the same 16x24 masked character from the
 * action2d fixture at the same destination over the same framebuffer, so the
 * only variable is the per-pixel work named in the line.
 *
 * Blit timings repeat into one small region without clearing it between calls:
 * a clear would put a 150 KB memset inside every sample and drown a
 * two-multiply difference, so these are steady-state per-pixel costs. The
 * full-screen paths are where memory traffic counts, and they are measured over
 * the whole viewport.
 */
static uint16_t paFb[A2_W * A2_H];
static uint8_t paIndex[2 * 16 * 24];
static VxpePalette2D paSpritePal{};   /* the character's own colours */
static VxpePalette2D paBig{};         /* 32 entries, for lock and quantise cost */
static VxpePalCache paCache{};
static VxpeSpritePal paChar{};
static VxpeBlit565 paCopy{}, paBlend{}, paDither{}, paAddBlend{}, paAddDither{};
static VxpeBlitPal paIdx{}, paIdxDither{};
static VxpeSpxWalker paWalker{};
static uint16_t paFadeColor = 0, paSkyTop = 0, paSkyBottom = 0;
static volatile int paSink = 0;
/* One timed unit maps this many sprite positions: seven bodies, two hundred
 * frames of a side-scroller, so the per-call figure is not one lucky call. */
static const int PA_MAP_UNITS = 200 * A2_SPRITES;
static const int PA_RAMP_UNITS = 100;

static void pa_fill_blit565(VxpeBlit565& op, uint8_t alpha, uint8_t blend, int dither) {
    op = VxpeBlit565{};
    op.src.x = 0; op.src.w = 16; op.src.h = 24;
    op.dst_x = 100; op.dst_y = 120; op.dst_w = 16; op.dst_h = 24;
    op.tint565 = 0xFFFFu; op.alpha = alpha; op.blend = blend;
    op.dither = (uint8_t)dither;
}

/* The indexed op carries no destination size: the indexed path is 1:1 by
 * design, which is also what makes it a fair match for the 565 blit above. */
static void pa_fill_blitpal(VxpeBlitPal& op, uint8_t alpha, uint8_t blend, int dither) {
    op = VxpeBlitPal{};
    op.src.x = 0; op.src.w = 16; op.src.h = 24;
    op.dst_x = 100; op.dst_y = 120;
    op.tint565 = 0xFFFFu; op.alpha = alpha; op.blend = blend;
    op.dither = (uint8_t)dither;
}

static void init_pixelart_fixture() {
    /* The index plane is derived from the character atlas itself, so an indexed
     * blit and a 565 blit put identical pixels down and the only difference is
     * the plane the sampler reads. */
    vxpe_pal_reset(&paSpritePal);
    vxpe_pal_cache_reset(&paCache);
    for (int i = 0; i < 2 * 16 * 24; ++i) {
        const uint16_t c = a2CharPx[i];
        bool known = false;
        for (int p = 0; p < paSpritePal.count; ++p) if (paSpritePal.color[p] == c) known = true;
        if (!known) vxpe_pal_add(&paSpritePal, c);
    }
    for (int i = 0; i < 2 * 16 * 24; ++i)
        paIndex[i] = vxpe_pal_index_cached(&paSpritePal, &paCache, a2CharPx[i]);
    paChar.index = paIndex; paChar.mask = a2CharMask;
    paChar.width = 32; paChar.height = 24; paChar.stride = 32;
    /* Holes come from the mask, exactly as in the 565 sprite, so the index-level
     * transparent test is switched off rather than pointed at an entry. */
    paChar.transparent = 0xFFu;

    pa_fill_blit565(paCopy, 255, VXPE_BLEND_COPY, 0);
    pa_fill_blit565(paBlend, 136, VXPE_BLEND_ALPHA, 0);
    pa_fill_blit565(paDither, 136, VXPE_BLEND_ALPHA, 1);
    pa_fill_blit565(paAddBlend, 128, VXPE_BLEND_ADD, 0);
    pa_fill_blit565(paAddDither, 128, VXPE_BLEND_ADD, 1);
    pa_fill_blitpal(paIdx, 255, VXPE_BLEND_COPY, 0);
    pa_fill_blitpal(paIdxDither, 136, VXPE_BLEND_ALPHA, 1);

    VxpeRamp2D cfg;
    vxpe_pal_ramp_default(&cfg);
    uint16_t colors[VXPE_PALETTE_MAX];
    const int n = vxpe_pal_ramp(colors, VXPE_PALETTE_MAX,
                              vxpe2d_rgb565(200, 90, 40), &cfg);
    vxpe_pal_from565(&paBig, colors, n);

    paFadeColor = vxpe2d_rgb565(24, 16, 40);
    paSkyTop = vxpe2d_rgb565(16, 28, 64);
    paSkyBottom = vxpe2d_rgb565(72, 168, 192);
    vxpe_spx_walk_init(&paWalker, 100, 85);
}

/* Every variant below starts from this background, so the census and the timings
 * all see the same destination state. */
static void pa_reset_bg(uint16_t bg) {
    vxpe2d_fill_rect(paFb, A2_W, A2_H, 0, 0, A2_W, A2_H, bg);
}

static void pa_b_copy() { vxpe2d_blit(paFb, A2_W, A2_H, &a2Char, &paCopy); }
static void pa_b_blend() { vxpe2d_blit(paFb, A2_W, A2_H, &a2Char, &paBlend); }
static void pa_b_dither() { vxpe2d_blit(paFb, A2_W, A2_H, &a2Char, &paDither); }
static void pa_b_add_blend() { vxpe2d_blit(paFb, A2_W, A2_H, &a2Char, &paAddBlend); }
static void pa_b_add_dither() { vxpe2d_blit(paFb, A2_W, A2_H, &a2Char, &paAddDither); }
static void pa_b_indexed() { vxpe_pal_blit(paFb, A2_W, A2_H, &paChar, &paSpritePal, &paIdx); }
static void pa_b_indexed_dither() {
    vxpe_pal_blit(paFb, A2_W, A2_H, &paChar, &paSpritePal, &paIdxDither);
}
static void pa_b_scaled565() {
    VxpeBlit565 op = paCopy;
    op.dst_w = 48; op.dst_h = 72;
    vxpe2d_blit(paFb, A2_W, A2_H, &a2Char, &op);
}

static void pa_o_blend() {
    vxpe2d_overlay_rect(paFb, A2_W, A2_H, 0, 0, A2_W, A2_H, paFadeColor, 136, VXPE_BLEND_ALPHA);
}
static void pa_o_dither() {
    vxpe2d_overlay_rect_dithered(paFb, A2_W, A2_H, 0, 0, A2_W, A2_H, paFadeColor, 136, VXPE_BLEND_ALPHA);
}
static void pa_g_blend() {
    vxpe2d_gradient_vertical(paFb, A2_W, A2_H, 0, 0, A2_W, A2_H, paSkyTop, paSkyBottom);
}
static void pa_g_dither() {
    vxpe2d_gradient_vertical_dithered(paFb, A2_W, A2_H, 0, 0, A2_W, A2_H, paSkyTop, paSkyBottom);
}

static void pa_l_warm() {
    vxpe_pal_lock_rect(&paBig, &paCache, paFb, A2_W, A2_H, 0, 0, A2_W, A2_H);
}
static void pa_l_warm_dither() {
    vxpe_pal_lock_rect_dither(&paBig, &paCache, paFb, A2_W, A2_H, 0, 0, A2_W, A2_H);
}

static void pa_m_floor() {
    for (int i = 0; i < 200; ++i) {
        for (int b = 0; b < A2_SPRITES; ++b) {
            const int wx = (int)(a2Bodies[b].x_q8 >> 8);
            paSink += vxpe_cam_to_screen_x(&a2Cam, wx);
        }
    }
}
static void pa_m_q8() {
    for (int i = 0; i < 200; ++i) {
        for (int b = 0; b < A2_SPRITES; ++b) {
            paSink += vxpe_cam_to_screen_x_q8(&a2Cam, a2Bodies[b].x_q8);
        }
    }
}
static void pa_m_walker() {
    for (int i = 0; i < PA_MAP_UNITS; ++i) paSink += vxpe_spx_walk_tick(&paWalker);
}
static void pa_m_ramp() {
    VxpeRamp2D cfg;
    vxpe_pal_ramp_default(&cfg);
    uint16_t out[VXPE_PALETTE_MAX];
    for (int i = 0; i < PA_RAMP_UNITS; ++i)
        paSink += vxpe_pal_ramp(out, VXPE_PALETTE_MAX, paSkyTop, &cfg);
}
static void pa_m_quantise() {
    /* Re-quantising a whole 32x24 character atlas onto a 32-entry palette, once
     * with the nearest cache and once without: this is the asset-import cost,
     * not a per-frame one. */
    for (int i = 0; i < 2 * 16 * 24; ++i) paSink += vxpe_pal_index(&paBig, a2CharPx[i]);
}
static void pa_m_quantise_cached() {
    for (int i = 0; i < 2 * 16 * 24; ++i)
        paSink += vxpe_pal_index_cached(&paBig, &paCache, a2CharPx[i]);
}

/* Counting distinct values is not enough on its own: a blended and a dithered
 * copy of the same three-colour sprite both show four colours on screen, because
 * the blend replaces the source instead of adding to it. What has to be counted
 * is the pixels whose value is neither the background nor an entry of the
 * sprite's own palette. */
static int pa_invented_rect(int x, int y, int w, int h, uint16_t bg,
                            const VxpePalette2D* palette) {
    int n = 0;
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            const uint16_t c = paFb[(size_t)(y + row) * A2_W + (x + col)];
            if (c == bg) continue;
            bool onPalette = false;
            for (int i = 0; i < palette->count; ++i)
                if (c == palette->color[i]) onPalette = true;
            if (!onPalette) ++n;
        }
    }
    return n;
}

/* Pixels whose value is neither the underlying art nor the colour the overlay
 * was handed - i.e. colours the compositing step invented. A dithered pass must
 * report zero; that is the whole technique in one number. */
static int pa_invented(const uint16_t* ref, uint16_t fade) {
    int n = 0;
    for (int i = 0; i < A2_W * A2_H; ++i) {
        const uint16_t c = paFb[i];
        if (c != ref[i] && c != fade) ++n;
    }
    return n;
}

/* Off-palette field, re-seeded between samples: a lock measured on an
 * already-locked buffer reports a cache hit and tells you nothing about the
 * nearest search a quantiser actually pays for. */
static void pa_seed_lock_field(uint32_t salt) {
    for (int y = 0; y < A2_H; ++y) {
        uint16_t* row = paFb + (size_t)y * A2_W;
        for (int x = 0; x < A2_W; ++x) {
            const uint32_t v = (uint32_t)(x * 8 + y * 3 + salt * 37);
            row[x] = (uint16_t)((v & 0xF800u) | ((v >> 5) & 0x07E0u) | ((v >> 11) & 0x001Fu));
        }
    }
}

/* One lock pass over a freshly seeded field, median of nine.
 *
 * Mode 0 passes no cache, so every pixel pays for a full nearest search; that is
 * the cost the cache exists to remove. Modes 1 and 2 both get a cache reset
 * before the timed pass, so plain and dithered are compared with the same number
 * of misses - without this the dithered path, which always builds its own
 * cache, looks eight times faster than the plain one for a reason that has
 * nothing to do with dithering. */
static double pa_bench_lock(int mode) {
    double samples[9];
    for (int s = 0; s < 9; ++s) {
        pa_seed_lock_field((uint32_t)(s + 1));
        if (mode != 0) vxpe_pal_cache_reset(&paCache);
        const auto start = Clock::now();
        if (mode == 0) vxpe_pal_lock_rect(&paBig, nullptr, paFb, A2_W, A2_H, 0, 0, A2_W, A2_H);
        else if (mode == 1) vxpe_pal_lock_rect(&paBig, &paCache, paFb, A2_W, A2_H, 0, 0, A2_W, A2_H);
        else vxpe_pal_lock_rect_dither(&paBig, &paCache, paFb, A2_W, A2_H, 0, 0, A2_W, A2_H);
        samples[s] = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    }
    std::sort(samples, samples + 9);
    return samples[4];
}

/* --- pixelorama paths ----------------------------------------------------
 *
 * The six modules the Pixelorama survey turned into core code: A the layer
 * blend-mode set, B the generalised dither matrices, C gradient map and
 * posterise, D sprite outline and drop shadow, E the tolerance recolour, and
 * F the animation cursor with tags, duration scale and onion skinning.
 *
 * Each line states the per-unit work it measured - a pixel, a helper call, a
 * ramp build - and every census figure printed beside it is re-derived from the
 * buffer that was actually drawn, from the fixture's own tables rather than from
 * the module's arithmetic, so a path that quietly stopped drawing cannot report
 * the count its documentation promises. Those censuses are checked, not just
 * printed: a failure raises pxSelfChecks and main exits 3.
 */
static const int PX_W = 240, PX_H = 320;
static const int PX_SCREEN = PX_W * PX_H;
static const int PX_LAYER = 64;                    /* A's effect layer */
static const int PX_LAYER_PX = PX_LAYER * PX_LAYER;
static const int PX_CALLS = 4096;                  /* helper-call units */
static const int PXB_W = 24, PXB_H = 24;           /* D's sprite body */
static const int PXB_X = 100, PXB_Y = 120;
static const int PXA_FRAMES = 12, PXA_FW = 16, PXA_FH = 24;
static const int PXA_COLS = 4, PXA_ROWS = 3;

static uint16_t px565[PX_SCREEN];
static uint16_t pxBefore[PX_SCREEN];
static uint8_t pxIndex[PX_SCREEN];
static uint16_t pxLayer[PX_LAYER_PX];
static uint8_t pxLayerIndex[PX_LAYER_PX];
static VxpePalette2D pxLayerPal{};
static VxpePalette2D pxArtPal{};
static VxpePalCache pxCache{};
static VxpeDitherPattern pxCustom{};
static const uint8_t PX_CUSTOM_CELLS[16] = {
    0, 128, 32, 160, 192, 64, 224, 96, 48, 176, 16, 144, 240, 112, 80, 208
};
static uint16_t pxKeys[4];
static uint16_t pxRamp[8];
static VxpeGradientMap2D pxMap{};
static VxpePosterize2D pxPostPlain{}, pxPostDither{};
static VxpePalGradientMap pxPalMap{};
/* E's two descriptors: the 565 surface is painted from the layer palette, so the
 * recolour that census runs is a pxLayerPal colour; the plane and palette forms
 * work on pxArtPal, whose entries the layer palette has no relation to, so they
 * get a descriptor aimed at an entry that is really in the plane. */
static VxpeReplaceColor565 pxTol{}, pxTolArt{};
static VxpePalette2D pxWorkPal{};
static uint16_t pxReplaced = 0;
static int pxAccepted = 0;
static uint8_t pxbMask[(PXB_W * PXB_H + 7) / 8];
static uint16_t pxbPixels[PXB_W * PXB_H];
static uint8_t pxbIndex[PXB_W * PXB_H];
static VxpePalette2D pxbPal{};
static VxpeSprite565 pxbSprite{};
static VxpeSpritePal pxbSpritePal{};
static VxpeOutlineOp pxOutline{};
static VxpeShadowOp pxShadow{};
static uint16_t pxaPixels[PXA_COLS * PXA_FW * PXA_ROWS * PXA_FH];
static uint8_t pxaMask[(PXA_COLS * PXA_FW * PXA_ROWS * PXA_FH + 7) / 8];
static VxpeRectI pxaFrames[PXA_FRAMES];
static uint16_t pxaDurations[PXA_FRAMES];
static VxpeAnimTag pxaTags[3];
static VxpeSprite565 pxaSheet{};
static VxpeAnimClip pxClipCycle{}, pxClipOnce{}, pxClipPing{}, pxClipLegacy{}, pxClipSlow{};
static VxpeAnimState pxState{};
static VxpeOnionSkin pxOnion{};
static volatile uint32_t pxSink = 0;
static int pxSelfChecks = 0;

/* The measurement knobs, because median_ms takes a bare function pointer and a
 * parameterised loop would put the loop's own work inside the sample. */
static uint8_t pxTimedMode = 0, pxTimedCoverage = 255, pxTimedDither = 0;
static const VxpeDitherPattern* pxTimedPattern = nullptr;
static const VxpeReplaceColor565* pxTimedTol = nullptr;
static const VxpeAnimClip* pxTimedClip = nullptr;
static const VxpeAnimTag* pxTimedTag = nullptr;
static int pxTimedOnionLayers = 3;

/* Rebuilt between the E censuses, so a claim about "how many pixels the fixture
 * holds of the target colour" is measured on art no earlier pass has eaten. */
static void px_fill_e_surface();

static void px_expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("SELFCHECK FAIL: %s\n", what);
        ++pxSelfChecks;
    }
}

static uint16_t px565of(int r, int g, int b) { return vxpe2d_rgb565((uint8_t)r, (uint8_t)g, (uint8_t)b); }

static void px_reset_bg(uint16_t bg) {
    vxpe2d_fill_rect(px565, PX_W, PX_H, 0, 0, PX_W, PX_H, bg);
}

static bool pxb_opaque(int sx, int sy) {
    const int i = sy * PXB_W + sx;
    return (pxbMask[i >> 3] & (uint8_t)(0x80u >> (i & 7))) != 0;
}

static int pxb_visible() {
    int n = 0;
    for (int y = 0; y < PXB_H; ++y)
        for (int x = 0; x < PXB_W; ++x) n += pxb_opaque(x, y);
    return n;
}

/* The index plane, rebuilt from the formula that made it. The E census needs it
 * pristine after the timed index remap has already collapsed one entry onto
 * another, so a byte it reports as untouched is a byte the fixture really drew. */
static void px_reset_index_plane() {
    for (int y = 0; y < PX_H; ++y) {
        for (int x = 0; x < PX_W; ++x) {
            pxIndex[y * PX_W + x] = (uint8_t)(((x / 8) + (y / 8) * 3) % 24);
        }
    }
}

static void init_pixelorama_fixture() {
    /* A: the layer is 64x64 of sixteen colours, and the same sixteen are the
     * palette, so the indexed and RGB565 forms of one composite can be required
     * to agree byte for byte instead of approximately. */
    uint16_t layerColors[16];
    for (int i = 0; i < 16; ++i) {
        const int t = i * 17;
        layerColors[i] = px565of(28 + t, 200 - t, 64 + (i & 3) * 40);
    }
    vxpe_pal_from565(&pxLayerPal, layerColors, 16);
    for (int y = 0; y < PX_LAYER; ++y) {
        for (int x = 0; x < PX_LAYER; ++x) {
            const uint8_t idx = (uint8_t)(((x / 4) + (y / 4) * 4) & 15);
            pxLayer[y * PX_LAYER + x] = pxLayerPal.color[idx];
            pxLayerIndex[y * PX_LAYER + x] = idx;
        }
    }

    /* B: an authored matrix alongside the four shipped ones, built through the
     * init that validates it rather than by filling the struct by hand. */
    vxpe_dither_pattern_init(&pxCustom, PX_CUSTOM_CELLS, 16, "custom16");

    /* C: four keys stretched to eight ramp colours, and a posterise at both
     * dither settings. */
    pxKeys[0] = px565of(24, 16, 48);
    pxKeys[1] = px565of(96, 44, 96);
    pxKeys[2] = px565of(210, 122, 60);
    pxKeys[3] = px565of(248, 240, 200);
    vxpe_gradient_ramp_from_keys(pxRamp, 8, pxKeys, 4);
    pxMap.ramp = pxRamp;
    pxMap.count = 8;
    vxpe_posterize_init(&pxPostPlain, 4, 0);
    vxpe_posterize_init(&pxPostDither, 4, 256);

    /* The indexed surface: a 24-entry palette over an index plane that covers the
     * whole viewport, so the plane paths have real work to do. */
    uint16_t artColors[24];
    for (int i = 0; i < 24; ++i) {
        const int t = i * 10;
        artColors[i] = px565of(30 + t, 40 + (t * 2) % 200, 200 - t);
    }
    vxpe_pal_from565(&pxArtPal, artColors, 24);
    px_reset_index_plane();
    {
        VxpeRamp2D cfg;
        vxpe_pal_ramp_default(&cfg);
        vxpe_pal_gradient_map_init(&pxPalMap, &pxArtPal, &pxArtPal, px565of(232, 176, 92),
                                   &cfg, 8, VXPE_PAL_GRADIENT_NO_TRANSPARENT);
    }

    /* E: a surface of sixteen known colours, one of which is the recolour target,
     * so the accepted-pixel census is a count of equal bytes. */
    px_fill_e_surface();
    pxReplaced = pxLayerPal.color[12];
    vxpe_replace_color_init(&pxTol, pxLayerPal.color[5], pxReplaced, 0);
    pxAccepted = 0;
    for (int i = 0; i < PX_SCREEN; ++i) pxAccepted += (px565[i] == pxLayerPal.color[5]);

    /* The two indexed forms work on pxIndex/pxArtPal, whose entries have no
     * relation to the layer palette, so a descriptor aimed at pxLayerPal would
     * accept nothing and the timed lines would measure a scan that could not bite.
     * Entry 7 of the art palette collapses onto entry 3. */
    vxpe_replace_color_init(&pxTolArt, pxArtPal.color[7], pxArtPal.color[3], 24);
    pxWorkPal = pxArtPal;
    pxTimedTol = &pxTol;

    /* D: a 24x24 masked body with its own palette, drawn as both a 565 sprite and
     * an indexed one so the two outline forms are timed on identical art. */
    uint16_t bodyColors[6];
    vxpe_pal_reset(&pxbPal);
    bodyColors[0] = px565of(18, 12, 26);
    for (int i = 1; i < 6; ++i) {
        bodyColors[i] = px565of(40 + i * 30, 90 + i * 22, 150 - i * 12);
    }
    for (int i = 0; i < 6; ++i) vxpe_pal_add(&pxbPal, bodyColors[i]);
    std::memset(pxbMask, 0, sizeof pxbMask);
    for (int y = 0; y < PXB_H; ++y) {
        for (int x = 0; x < PXB_W; ++x) {
            const int d = (x - 12) * (x - 12) + (y - 12) * (y - 12) * 2;
            const bool inside = d <= 150;
            uint8_t idx = 0;
            if (inside) {
                const int ring = d > 120 ? 1 : d > 80 ? 2 : d > 40 ? 3 : d > 16 ? 4 : 5;
                idx = (uint8_t)ring;
                const int i = y * PXB_W + x;
                pxbMask[i >> 3] |= (uint8_t)(0x80u >> (i & 7));
            }
            pxbIndex[y * PXB_W + x] = idx;
            pxbPixels[y * PXB_W + x] = pxbPal.color[idx];
        }
    }
    pxbSprite.pixels = pxbPixels; pxbSprite.mask = pxbMask;
    pxbSprite.width = PXB_W; pxbSprite.height = PXB_H;
    pxbSprite.stride = PXB_W; pxbSprite.opaque = 0;
    pxbSpritePal.index = pxbIndex; pxbSpritePal.mask = nullptr;
    pxbSpritePal.width = PXB_W; pxbSpritePal.height = PXB_H;
    pxbSpritePal.stride = PXB_W; pxbSpritePal.transparent = 0;

    std::memset(&pxOutline, 0, sizeof pxOutline);
    pxOutline.dst_x = (int16_t)PXB_X;
    pxOutline.dst_y = (int16_t)PXB_Y;
    pxOutline.color565 = px565of(248, 240, 96);
    pxOutline.width = 1;
    pxOutline.brush = VXPE_OUTLINE_DIAMOND;
    pxOutline.alpha = 255;
    pxOutline.border_only = 1;
    std::memset(&pxShadow, 0, sizeof pxShadow);
    pxShadow.dst_x = (int16_t)PXB_X;
    pxShadow.dst_y = (int16_t)PXB_Y;
    pxShadow.dx = 3;
    pxShadow.dy = 4;
    pxShadow.color565 = px565of(10, 8, 20);
    pxShadow.alpha = 160;

    /* F: twelve frames of a bouncing ball laid out 4x3 on one sheet, with tags
     * for walk / attack / hurt and a per-frame duration so the scale has
     * something to scale. */
    std::memset(pxaMask, 0, sizeof pxaMask);
    for (int f = 0; f < PXA_FRAMES; ++f) {
        const int cx = (f % 4) * PXA_FW, cy = (f / 4) * PXA_FH;
        pxaFrames[f] = VxpeRectI{(int16_t)cx, (int16_t)cy, (int16_t)PXA_FW, (int16_t)PXA_FH};
        pxaDurations[f] = (uint16_t)(40 + (f % 3) * 20);
        const int bx = 2 + (f * 5) % 11;
        const int by = 12 - (f % 5) * 2;
        for (int y = 0; y < PXA_FH; ++y) {
            for (int x = 0; x < PXA_FW; ++x) {
                const int gx = cx + x, gy = cy + y;
                const int i = gy * (PXA_COLS * PXA_FW) + gx;
                const bool ball = (x - bx) * (x - bx) + (y - by) * (y - by) <= 16;
                const bool plinth = y >= 20 && x >= 1 && x <= 14;
                pxaPixels[i] = ball ? px565of(240, 200 - f * 8, 60)
                                    : (plinth ? px565of(60, 70, 96) : px565of(20, 16, 30));
                if (ball || plinth) pxaMask[i >> 3] |= (uint8_t)(0x80u >> (i & 7));
            }
        }
    }
    pxaTags[0] = VxpeAnimTag{"walk", 0, 5};
    pxaTags[1] = VxpeAnimTag{"attack", 6, 9};
    pxaTags[2] = VxpeAnimTag{"hurt", 10, 11};
    pxClipOnce.frames = pxaFrames; pxClipOnce.durations_ms = pxaDurations;
    pxClipOnce.frame_count = PXA_FRAMES; pxClipOnce.frame_ms = 40;
    pxClipOnce.mode = VXPE_ANIM_MODE_ONCE;
    pxClipOnce.tags = pxaTags; pxClipOnce.tag_count = 3;
    pxClipCycle = pxClipOnce; pxClipCycle.mode = VXPE_ANIM_MODE_CYCLE;
    pxClipPing = pxClipOnce; pxClipPing.mode = VXPE_ANIM_MODE_PINGPONG;
    pxClipSlow = pxClipOnce; pxClipSlow.duration_scale_q8 = 512;
    pxClipLegacy = pxClipOnce; pxClipLegacy.mode = VXPE_ANIM_MODE_LEGACY;
    pxClipLegacy.loop = 1; pxClipLegacy.ping_pong = 0;
    pxaSheet.pixels = pxaPixels; pxaSheet.mask = pxaMask;
    pxaSheet.width = (uint16_t)(PXA_COLS * PXA_FW);
    pxaSheet.height = (uint16_t)(PXA_ROWS * PXA_FH);
    pxaSheet.stride = (uint16_t)(PXA_COLS * PXA_FW);
    pxaSheet.opaque = 0;
    pxOnion.past = 3; pxOnion.future = 3;
    pxOnion.opacity = VXPE_ONION_OPACITY_DEFAULT;
    pxOnion.blue_red = 1;
}

/* --- timed units ---------------------------------------------------------- */
static void px_a_layer_rect() {
    VxpeBlendOp op{};
    op.mode = pxTimedMode;
    op.coverage = pxTimedCoverage;
    op.dither = pxTimedDither;
    op.opaque = 1;
    vxpe2d_blend_rect(px565, PX_W, PX_H, pxLayer, PX_LAYER, PX_LAYER, 0, 88, 128, &op);
}
static void px_a_layer_rect_pal() {
    VxpeBlendOp op{};
    op.mode = pxTimedMode;
    op.coverage = pxTimedCoverage;
    op.dither = pxTimedDither;
    op.opaque = 1;
    vxpe2d_blend_rect_pal(px565, PX_W, PX_H, pxLayerIndex, PX_LAYER, PX_LAYER, 0,
                          &pxLayerPal, 0xFF, 88, 128, &op);
}
static void px_a_blend_pair() {
    for (int i = 0; i < PX_CALLS; ++i)
        pxSink += vxpe_blend565(pxLayer[0], pxLayer[7], pxTimedMode);
}
static void px_a_cover_pair() {
    for (int i = 0; i < PX_CALLS; ++i)
        pxSink += vxpe_blend_cover565(pxLayer[0], pxLayer[7], pxTimedMode, 136);
}

static void px_b_fill() {
    vxpe2d_fill_rect_dithered(px565, PX_W, PX_H, 0, 0, PX_W, PX_H, px565of(240, 240, 240),
                              pxTimedCoverage, pxTimedPattern);
}
static void px_b_fill_plain() {
    vxpe2d_fill_rect(px565, PX_W, PX_H, 0, 0, PX_W, PX_H, px565of(240, 240, 240));
}
static void px_b_cell() {
    for (int i = 0; i < PX_CALLS; ++i)
        pxSink += vxpe_dither_pattern_cell(pxTimedPattern, i & 1023, (i / 64) & 1023);
}
static void px_b_owned() {
    for (int i = 0; i < PX_CALLS; ++i)
        pxSink += vxpe_dither_pattern_owned(pxTimedPattern, i & 1023, (i / 64) & 1023, 136);
}

static void px_c_map_rect() {
    vxpe2d_gradient_map_rect(px565, PX_W, PX_H, 0, 0, PX_W, PX_H, &pxMap);
}
static void px_c_poster_plain() {
    vxpe_posterize_rect(px565, PX_W, PX_H, 0, 0, PX_W, PX_H, &pxPostPlain);
}
static void px_c_poster_dither() {
    vxpe_posterize_rect(px565, PX_W, PX_H, 0, 0, PX_W, PX_H, &pxPostDither);
}
static void px_c_pal_rect() {
    /* in-place: every byte is read once and written once, which is the common call */
    vxpe_pal_gradient_map_rect(pxIndex, pxIndex, PX_W, PX_H, 0, 0, 0, PX_W, PX_H, &pxPalMap);
}
static void px_c_luma() {
    for (int i = 0; i < PX_CALLS; ++i) pxSink += vxpe_luma709_565(pxLayer[i & 4095]);
}
static void px_c_keys() {
    for (int i = 0; i < 64; ++i) pxSink += vxpe_gradient_ramp_from_keys(pxRamp, 8, pxKeys, 4);
}

static void px_d_outline565() {
    vxpe2d_blit_outline565(px565, PX_W, PX_H, &pxbSprite, &pxOutline);
}
static void px_d_outlinepal() {
    vxpe2d_blit_outline_pal(px565, PX_W, PX_H, &pxbSpritePal, &pxbPal, &pxOutline);
}
static void px_d_shadow565() {
    vxpe2d_blit_shadow565(px565, PX_W, PX_H, &pxbSprite, &pxShadow);
}
static void px_d_shadowpal() {
    vxpe2d_blit_shadow_pal(px565, PX_W, PX_H, &pxbSpritePal, &pxbPal, &pxShadow);
}
static void px_d_plain_blit() {
    VxpeBlit565 op{};
    op.src = VxpeRectI{0, 0, PXB_W, PXB_H};
    op.dst_x = PXB_X; op.dst_y = PXB_Y;
    op.dst_w = PXB_W; op.dst_h = PXB_H;
    op.tint565 = 0xFFFFu; op.alpha = 255u; op.blend = VXPE_BLEND_COPY;
    vxpe2d_blit(px565, PX_W, PX_H, &pxbSprite, &op);
}

static void px_e_rect() {
    vxpe2d_replace_color_rect(px565, px565, PX_W, PX_H, 0, 0, 0, PX_W, PX_H, pxTimedTol);
}
static void px_e_match() {
    for (int i = 0; i < PX_CALLS; ++i) pxSink += vxpe_replace_color_match565(pxTimedTol, pxLayer[i & 4095]);
}
/* Steady state, like the blit lines: the band is already collapsed, so this is
 * the cost of asking the question of a palette that has nothing left to answer.
 * The first pass, which is the one that rewrites, is measured un-timed in the
 * census below and reported as an entry count rather than as a rate. */
static void px_e_pal_entries() {
    for (int i = 0; i < 256; ++i) pxSink += (uint32_t)vxpe_pal_replace_color(&pxWorkPal, &pxTolArt);
}
static void px_e_index_rect() {
    vxpe_pal_replace_index_rect(pxIndex, PX_W, PX_H, 0, 0, 0, PX_W, PX_H, &pxArtPal, &pxTolArt,
                                0xFF, 3);
}

/* A single cursor advance is a handful of integer comparisons, which lands below
 * the clock's resolution: the first run of this section printed 0.0 for all five
 * arms, and a 0.0 in a benchmark line is a timer that failed, not work that was
 * free. So each timed call runs PX_CALLS advances and the print divides. That is
 * only honest because every arm keeps moving - cycle, ping-pong and the tagged
 * region never settle, and the once arm resets inside its own loop, because a
 * settled once cursor takes the early return and would price the guard instead
 * of the walk. */
static void px_f_step() {
    for (int i = 0; i < PX_CALLS; ++i)
        vxpe_anim_step(&pxState, pxTimedClip, pxTimedTag, 16);
}
static void px_f_step_reset() {
    for (int i = 0; i < PX_CALLS; ++i) {
        vxpe_anim_reset_at(&pxState, pxTimedClip, pxTimedTag);
        vxpe_anim_step(&pxState, pxTimedClip, pxTimedTag, 16);
    }
}
static void px_f_duration() {
    for (int i = 0; i < PX_CALLS; ++i) pxSink += vxpe_anim_frame_duration_ms(&pxClipCycle, (uint16_t)(i % PXA_FRAMES));
}
static void px_f_legacy_update() {
    for (int i = 0; i < PX_CALLS; ++i) vxpe2d_anim_update(&pxState, &pxClipLegacy, 16);
}
static void px_f_dispatch_update() {
    for (int i = 0; i < PX_CALLS; ++i) vxpe2d_anim_update(&pxState, &pxClipCycle, 16);
}
static void px_f_onion_fill() {
    VxpeBlit565 out{};
    for (int layer = 1; layer <= pxTimedOnionLayers; ++layer) {
        pxSink += (uint32_t)vxpe_onion_blit(&pxClipCycle, &pxOnion, 6, layer, 0, 20, 40,
                                            PXA_FW, PXA_FH, &out);
        pxSink += (uint32_t)vxpe_onion_blit(&pxClipCycle, &pxOnion, 6, layer, 1, 20, 40,
                                            PXA_FW, PXA_FH, &out);
    }
}
/* The real frame, on top of whatever ghosts are under it. */
static void px_f_body() {
    VxpeBlit565 body{};
    body.src = pxaFrames[pxState.frame];
    body.dst_x = 20; body.dst_y = 40;
    body.dst_w = PXA_FW; body.dst_h = PXA_FH;
    body.tint565 = 0xFFFFu; body.alpha = 255u; body.blend = VXPE_BLEND_COPY;
    vxpe2d_blit(px565, PX_W, PX_H, &pxaSheet, &body);
}
static void px_f_onion_frame() {
    VxpeBlit565 out{};
    vxpe2d_anim_update(&pxState, &pxClipCycle, 16);
    for (int layer = 1; layer <= pxTimedOnionLayers; ++layer) {
        if (vxpe_onion_blit(&pxClipCycle, &pxOnion, pxState.frame, layer, 0, 20, 40,
                            PXA_FW, PXA_FH, &out)) {
            vxpe2d_blit(px565, PX_W, PX_H, &pxaSheet, &out);
        }
        if (vxpe_onion_blit(&pxClipCycle, &pxOnion, pxState.frame, layer, 1, 20, 40,
                            PXA_FW, PXA_FH, &out)) {
            vxpe2d_blit(px565, PX_W, PX_H, &pxaSheet, &out);
        }
    }
    px_f_body();
}

/* --- censuses ------------------------------------------------------------- */
static int px_distinct(int x, int y, int w, int h, uint16_t* set, int set_cap) {
    int n = 0;
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            const uint16_t c = px565[(size_t)(y + row) * PX_W + (x + col)];
            bool seen = false;
            for (int i = 0; i < n; ++i) seen |= (set[i] == c);
            if (!seen && n < set_cap) set[n++] = c;
        }
    }
    return n;
}

static int px_distinct_codes(int x, int y, int w, int h, int shift, int mask) {
    static uint16_t codes[64];
    int n = 0;
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            const int c = (px565[(size_t)(y + row) * PX_W + (x + col)] >> shift) & mask;
            bool seen = false;
            for (int i = 0; i < n; ++i) seen |= (codes[i] == (uint16_t)c);
            if (!seen && n < 64) codes[n++] = (uint16_t)c;
        }
    }
    return n;
}

/* Pixels the matrix owns, read off the fixture's own table: the fill's rule is
 * documented as coverage >= cell(screen), so this counts the same thing by a
 * second route and a fill that clipped or phased wrong shows up. */
static int px_owned_scan(const VxpeDitherPattern& p, int x0, int y0, int w, int h,
                         int coverage) {
    if (coverage >= 255) return w * h;
    if (coverage <= 0) return 0;
    int n = 0;
    for (int y = y0; y < y0 + h; ++y) {
        for (int x = x0; x < x0 + w; ++x) {
            if (coverage >= p.cells[(y & p.mask) * p.size + (x & p.mask)]) ++n;
        }
    }
    return n;
}

static void px_count_changed(int x, int y, int w, int h, int* changed, int* ring,
                             int* body_changed) {
    int c = 0, r = 0, b = 0;
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            const int sx = x + col, sy = y + row;
            if (px565[(size_t)sy * PX_W + sx] == pxBefore[(size_t)sy * PX_W + sx]) continue;
            ++c;
            const bool in_body = sx >= PXB_X && sx < PXB_X + PXB_W &&
                                 sy >= PXB_Y && sy < PXB_Y + PXB_H;
            if (in_body && pxb_opaque(sx - PXB_X, sy - PXB_Y)) { ++b; } else { ++r; }
        }
    }
    *changed = c; *ring = r; *body_changed = b;
}

/* The E surface, rebuilt so a census can measure a pass over art that an earlier
 * pass has not already recoloured. */
static void px_fill_e_surface() {
    px_reset_bg(0x4A5Au);
    for (int y = 0; y < PX_H; y += 8) {
        for (int x = 0; x < PX_W; x += 8) {
            const uint16_t c = pxLayerPal.color[((x / 8) + (y / 8) * 3) & 15];
            for (int dy = 0; dy < 8 && y + dy < PX_H; ++dy)
                for (int dx = 0; dx < 8 && x + dx < PX_W; ++dx)
                    px565[(size_t)(y + dy) * PX_W + (x + dx)] = c;
        }
    }
}

/* Pixels a step repainted with a colour that was neither already there nor one
 * the source owns - the "ordered dither invents nothing" test, on A's layer. */
static int px_invented(int x, int y, int w, int h, const VxpePalette2D* allowed) {
    int n = 0;
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            const int sx = x + col, sy = y + row;
            const uint16_t c = px565[(size_t)sy * PX_W + sx];
            if (c == pxBefore[(size_t)sy * PX_W + sx]) continue;
            bool known = false;
            for (int i = 0; i < allowed->count; ++i) known |= (c == allowed->color[i]);
            if (!known) ++n;
        }
    }
    return n;
}

static int px_changed(int x, int y, int w, int h) {
    int n = 0;
    for (int row = 0; row < h; ++row)
        for (int col = 0; col < w; ++col)
            n += px565[(size_t)(y + row) * PX_W + (x + col)] !=
                 pxBefore[(size_t)(y + row) * PX_W + (x + col)];
    return n;
}

#define PX_LAYER_X 88
#define PX_LAYER_Y 128

/* The layer window, out of the screen and back in again. The censuses compare two
 * passes over the same rectangle, and the screen is 240 wide while the layer is 64,
 * so the copy has to walk rows - a flat memcpy of the buffer's head would compare
 * the first sixteen rows of the screen against the last sixteen columns of the
 * layer and find every pixel different. */
static void px_grab_layer(uint16_t* dst) {
    for (int row = 0; row < PX_LAYER; ++row)
        std::memcpy(dst + (size_t)row * PX_LAYER,
                    px565 + (size_t)(PX_LAYER_Y + row) * PX_W + PX_LAYER_X,
                    PX_LAYER * sizeof(uint16_t));
}

static int px_layer_equal(const uint16_t* a, const uint16_t* b) {
    int n = 0;
    for (int i = 0; i < PX_LAYER_PX; ++i) n += (a[i] == b[i]);
    return n;
}

/* Pixels the historic step owns, from the shipped matrix's own cells and the rule
 * VxpBlend2D.cpp documents (`coverage > cell * 17`). The window is a whole number
 * of 4x4 blocks on a 4-aligned origin, so the count does not depend on where the
 * phase starts and the number is a second route to what the renderer drew. */
static int px_bayer4_owned(int coverage, int pixels) {
    int cells = 0;
    for (int i = 0; i < 16; ++i) cells += coverage > (int)vxpe_bayer4[i] * 17;
    return pixels / 16 * cells;
}

static void pixelorama_report(int frames) {
    struct NamedMode { const char* name; uint8_t mode; };
    static const NamedMode PX_MODES[] = {
        {"copy", VXPE_BLEND_COPY},           {"alpha", VXPE_BLEND_ALPHA},
        {"multiply", VXPE_BLEND_MULTIPLY},   {"screen", VXPE_BLEND_SCREEN},
        {"overlay", VXPE_BLEND_OVERLAY},     {"hard_light", VXPE_BLEND_HARD_LIGHT},
        {"soft_light", VXPE_BLEND_SOFT_LIGHT}, {"difference", VXPE_BLEND_DIFFERENCE},
        {"exclusion", VXPE_BLEND_EXCLUSION}, {"subtract", VXPE_BLEND_SUBTRACT},
        {"divide", VXPE_BLEND_DIVIDE},       {"hue", VXPE_BLEND_HUE},
        {"saturation", VXPE_BLEND_SATURATION}, {"color", VXPE_BLEND_COLOR},
        {"luminosity", VXPE_BLEND_LUMINOSITY}
    };
    static const int PX_MODE_COUNT = (int)(sizeof(PX_MODES) / sizeof(PX_MODES[0]));
    static const VxpeDitherPattern* PX_PATTERNS[5] = {
        &vxpe_dither_pattern_bayer2, &vxpe_dither_pattern_bayer4,
        &vxpe_dither_pattern_bayer8, &vxpe_dither_pattern_bayer16, &pxCustom
    };
    static const char* PX_PATTERN_NAMES[5] = {"bayer2", "bayer4", "bayer8", "bayer16", "custom16"};

    std::puts("");
    std::puts("pixelorama A-F (median per unit, steady state; host clock, not device FPS)");

    /* --- A: the blend-mode set ------------------------------------------- */
    pxTimedCoverage = 255; pxTimedDither = 0;
    std::fputs("pixelorama A layer composite, 64x64 source at full coverage, ns/px (4096 px/call):", stdout);
    double pxModeNs[16];
    for (int i = 0; i < PX_MODE_COUNT; ++i) {
        pxTimedMode = PX_MODES[i].mode;
        pxModeNs[i] = median_ms(px_a_layer_rect, frames) * 1e6 / PX_LAYER_PX;
        std::printf(" %s %.1f", PX_MODES[i].name, pxModeNs[i]);
    }
    std::puts("");
    /* The two ends of the table: the arithmetic mode that costs three multiplies
     * and the HLS mode that costs a hue trip, each at full coverage, then at a
     * partial one where every pixel is blended toward, then with the same partial
     * coverage dithered, where a pixel is either wholly painted or wholly skipped.
     * The copy baseline is on the same line because it is the floor the other two
     * are measured against, and because the dithered arm can legitimately come out
     * under the blended one - it is not doing the same work per pixel. */
    {
        static const char* PX_ARM_TAG[3] = {"@255", "@136", "@136-dither"};
        pxTimedMode = VXPE_BLEND_COPY; pxTimedCoverage = 255; pxTimedDither = 0;
        const double copyBase = median_ms(px_a_layer_rect, frames) * 1e6 / PX_LAYER_PX;
        std::printf("pixelorama A marginal cost, ns/px averaged over the rectangle:"
                    " copy@255 %.1f", copyBase);
        for (int arm = 0; arm < 3; ++arm) {
            pxTimedCoverage = (uint8_t)(arm == 0 ? 255 : 136);
            pxTimedDither = (uint8_t)(arm == 2 ? 1 : 0);
            pxTimedMode = VXPE_BLEND_MULTIPLY;
            const double mul = median_ms(px_a_layer_rect, frames) * 1e6 / PX_LAYER_PX;
            pxTimedMode = VXPE_BLEND_LUMINOSITY;
            const double lum = median_ms(px_a_layer_rect, frames) * 1e6 / PX_LAYER_PX;
            std::printf(" | multiply%s %.1f luminosity%s %.1f",
                        PX_ARM_TAG[arm], mul, PX_ARM_TAG[arm], lum);
        }
        std::puts("");
    }
    pxTimedMode = VXPE_BLEND_MULTIPLY; pxTimedCoverage = 255; pxTimedDither = 0;
    const double pairMul = median_ms(px_a_blend_pair, frames) * 1e6 / PX_CALLS;
    const double coverMul = median_ms(px_a_cover_pair, frames) * 1e6 / PX_CALLS;
    pxTimedMode = VXPE_BLEND_LUMINOSITY;
    const double pairLum = median_ms(px_a_blend_pair, frames) * 1e6 / PX_CALLS;
    const double coverLum = median_ms(px_a_cover_pair, frames) * 1e6 / PX_CALLS;
    pxTimedMode = VXPE_BLEND_SOFT_LIGHT;
    const double pairSoft = median_ms(px_a_blend_pair, frames) * 1e6 / PX_CALLS;
    std::printf("pixelorama A single-pair helpers, ns/call: blend565 multiply %.1f | soft_light %.1f"
                " | luminosity %.1f | cover565 at 136 multiply %.1f luminosity %.1f\n",
                pairMul, pairSoft, pairLum, coverMul, coverLum);

    /* A censuses: the indexed layer is the same picture as the 565 one, an unknown
     * id is COPY, and a dithered layer paints whole cells.
     *
     * The dither claim is deliberately not "it invents no colour". op.dither
     * thresholds the *coverage*, and VxpBlend2D.cpp then calls the un-covered mode:
     * an owned cell gets the blend at full strength, a skipped cell keeps the
     * backdrop. So the dithered pass is not a sparser version of the blended one,
     * it is a different picture - which is exactly what the pixel-by-pixel
     * prediction below checks, and what measuring only the owned count would have
     * let pass with the wrong law in the documentation. */
    {
        const uint16_t A_BG = px565of(30, 34, 44);
        static uint16_t blended[PX_LAYER_PX], asIndex[PX_LAYER_PX], dithered[PX_LAYER_PX];

        px_reset_bg(A_BG);
        std::memcpy(pxBefore, px565, sizeof pxBefore);
        pxTimedMode = VXPE_BLEND_MULTIPLY; pxTimedCoverage = 136; pxTimedDither = 0;
        px_a_layer_rect();
        const int changed565 = px_changed(PX_LAYER_X, PX_LAYER_Y, PX_LAYER, PX_LAYER);
        px_grab_layer(blended);
        const int inventedBlend = px_invented(PX_LAYER_X, PX_LAYER_Y, PX_LAYER, PX_LAYER,
                                              &pxLayerPal);

        px_reset_bg(A_BG);
        std::memcpy(pxBefore, px565, sizeof pxBefore);
        px_a_layer_rect_pal();
        const int changedPal = px_changed(PX_LAYER_X, PX_LAYER_Y, PX_LAYER, PX_LAYER);
        px_grab_layer(asIndex);
        const int disagree = PX_LAYER_PX - px_layer_equal(blended, asIndex);
        const double idxNs = median_ms(px_a_layer_rect_pal, frames) * 1e6 / PX_LAYER_PX;
        const double mulNs = median_ms(px_a_layer_rect, frames) * 1e6 / PX_LAYER_PX;

        px_reset_bg(A_BG);
        std::memcpy(pxBefore, px565, sizeof pxBefore);
        pxTimedDither = 1;
        px_a_layer_rect();
        const int ownedDither = px_changed(PX_LAYER_X, PX_LAYER_Y, PX_LAYER, PX_LAYER);
        px_grab_layer(dithered);
        /* Predict the dithered pass pixel by pixel: the matrix's own rule names the
         * cells it owns, an owned cell takes vxpe_blend565 (the mode at full
         * strength) and a skipped one keeps the backdrop. That is also the answer to
         * why the dithered pixels do not match the blended pass - op.dither is not a
         * cheaper way to average, it replaces the average with a decision, so the
         * two passes are two different pictures by design and the count of cells is
         * the only thing they share. */
        int ownedPredicted = 0, predictedExact = 0, matchesBlended = 0;
        for (int row = 0; row < PX_LAYER; ++row) {
            for (int col = 0; col < PX_LAYER; ++col) {
                const int i = row * PX_LAYER + col;
                const bool owned = 136 > (int)vxpe_bayer4[((PX_LAYER_Y + row) & 3) * 4
                                                           + ((PX_LAYER_X + col) & 3)] * 17;
                const uint16_t want = owned
                    ? vxpe_blend565(A_BG, pxLayer[i], VXPE_BLEND_MULTIPLY) : A_BG;
                ownedPredicted += owned;
                predictedExact += (dithered[i] == want);
                matchesBlended += (dithered[i] == blended[i]);
            }
        }
        const int skipped = px_bayer4_owned(136, PX_LAYER_PX);
        int onBackdrop = 0;
        for (int i = 0; i < PX_LAYER_PX; ++i) onBackdrop += (dithered[i] == A_BG);
        pxTimedDither = 0;

        /* An id past the table is the editor's switch default, which is NORMAL -
         * so it has to be pixel-identical to COPY, not merely plausible. */
        px_reset_bg(A_BG);
        pxTimedMode = 99; pxTimedCoverage = 255;
        px_a_layer_rect();
        static uint16_t px99[PX_LAYER_PX];
        px_grab_layer(px99);
        px_reset_bg(A_BG);
        pxTimedMode = VXPE_BLEND_COPY;
        px_a_layer_rect();
        static uint16_t copyBuf[PX_LAYER_PX];
        px_grab_layer(copyBuf);
        const int unknownMatches = px_layer_equal(px99, copyBuf);

        std::printf("pixelorama A census: 565 layer at 136 changed %d of %d px and mixed %d of them"
                    " | indexed layer disagrees on %d px and changed %d (565 %.1f ns/px vs indexed"
                    " %.1f ns/px) | dithered layer owns %d cells, whole-window rule says %d, phase"
                    " walk says %d, %d of %d px match the prediction, %d px still exactly the backdrop,"
                    " %d px happen to equal the blended pass"
                    " | unknown id 99 vs copy differs on %d px\n",
                    changed565, PX_LAYER_PX, inventedBlend, disagree, changedPal, mulNs, idxNs,
                    ownedDither, skipped, ownedPredicted, predictedExact, PX_LAYER_PX, onBackdrop,
                    matchesBlended, PX_LAYER_PX - unknownMatches);
        px_expect(disagree == 0 && changedPal == PX_LAYER_PX,
                  "A: the indexed layer draws the same picture as the 565 layer");
        px_expect(changed565 == PX_LAYER_PX, "A: the blended layer paints its whole rectangle");
        px_expect(inventedBlend > 0, "A: the blended layer really does mix new colours in");
        px_expect(ownedDither == skipped && ownedDither == ownedPredicted,
                  "A: a dithered layer owns exactly the cells its matrix threshold names");
        px_expect(predictedExact == PX_LAYER_PX,
                  "A: every dithered pixel is the full mode on an owned cell and the backdrop"
                  " on a skipped one");
        px_expect(onBackdrop == PX_LAYER_PX - skipped,
                  "A: the cells a dithered layer skips keep the backdrop untouched");
        px_expect(skipped > 0 && skipped < PX_LAYER_PX,
                  "A: coverage 136 dithers part of the layer, not all or none of it");
        px_expect(unknownMatches == PX_LAYER_PX,
                  "A: a mode id past the table is COPY, pixel for pixel");
    }

    /* --- B: the generalised matrices ------------------------------------- */
    std::fputs("pixelorama B full-screen 240x320 dithered fill at coverage 136, ns/px (76800 px):", stdout);
    for (int i = 0; i < 5; ++i) {
        pxTimedPattern = PX_PATTERNS[i];
        pxTimedCoverage = 136;
        std::printf(" %s %.1f", PX_PATTERN_NAMES[i],
                    median_ms(px_b_fill, frames) * 1e6 / PX_SCREEN);
    }
    pxTimedPattern = nullptr;
    std::printf(" | plain fill %.1f\n", median_ms(px_b_fill_plain, frames) * 1e6 / PX_SCREEN);
    std::fputs("pixelorama B per-helper-call ns: cell()", stdout);
    for (int i = 0; i < 5; ++i) {
        pxTimedPattern = PX_PATTERNS[i];
        std::printf(" %s %.2f", PX_PATTERN_NAMES[i],
                    median_ms(px_b_cell, frames) * 1e6 / PX_CALLS);
    }
    std::fputs("| owned()", stdout);
    for (int i = 0; i < 5; ++i) {
        std::printf(" %s %.2f", PX_PATTERN_NAMES[i],
                    median_ms(px_b_owned, frames) * 1e6 / PX_CALLS);
    }
    std::puts("");

    /* B census: the matrix's own cells, counted independently of the fill. */
    {
        static const int COV[3] = {0, 136, 255};
        std::puts("pixelorama B census, whole-screen owned cells vs the matrix's own thresholds:");
        for (int i = 0; i < 5; ++i) {
            std::printf("  %-8s", PX_PATTERN_NAMES[i]);
            for (int c = 0; c < 3; ++c) {
                const int coverage = COV[c];
                px_reset_bg(px565of(20, 20, 30));
                std::memcpy(pxBefore, px565, sizeof pxBefore);
                pxTimedPattern = PX_PATTERNS[i];
                pxTimedCoverage = (uint8_t)coverage;
                px_b_fill();
                const int changed = px_changed(0, 0, PX_W, PX_H);
                const int scan = px_owned_scan(*PX_PATTERNS[i], 0, 0, PX_W, PX_H, coverage);
                std::printf(" cov%d: drew %d scan %d%s |", coverage, changed, scan,
                            changed == scan ? " ok" : " MISMATCH");
                px_expect(changed == scan,
                          "B: the fill owns exactly the cells the matrix says it does");
            }
            std::puts("");
        }
    }

    /* --- C: gradient map and posterise ----------------------------------- */
    {
        const double mapNs = median_ms(px_c_map_rect, frames) * 1e6 / PX_SCREEN;
        const double postNs = median_ms(px_c_poster_plain, frames) * 1e6 / PX_SCREEN;
        const double postDitherNs = median_ms(px_c_poster_dither, frames) * 1e6 / PX_SCREEN;
        const double palMapNs = median_ms(px_c_pal_rect, frames) * 1e6 / PX_SCREEN;
        std::printf("pixelorama C full-screen 240x320 per pixel: gradient map %.1f ns/px (LUT read + 2 shifts)"
                    " | posterise dither 0 %.1f | posterise dither 256 %.1f | indexed plane map %.1f ns/byte\n",
                    mapNs, postNs, postDitherNs, palMapNs);
        std::printf("pixelorama C helpers, ns/call: luma709 %.2f | ramp-from-keys build (4 keys, 8 colours) %.1f us\n",
                    median_ms(px_c_luma, frames) * 1e6 / PX_CALLS,
                    median_ms(px_c_keys, frames) * 1000.0 / 64);

        /* Census: a gradient map can only ever land on its ramp, a posterise can
         * only ever land on its grid, and the dithered grid is the wider one. */
        static uint16_t set[64];
        for (int i = 0; i < PX_SCREEN; ++i) {
            const int t = (i % PX_W) * 255 / (PX_W - 1);
            px565[i] = px565of(t, (t * 3) / 4, 255 - t);
        }
        std::memcpy(pxBefore, px565, sizeof pxBefore);
        px_c_map_rect();
        const int mappedColors = px_distinct(0, 0, PX_W, PX_H, set, 64);
        px_reset_bg(px565of(40, 40, 60));
        for (int i = 0; i < PX_SCREEN; ++i) {
            const int t = (i % PX_W) * 255 / (PX_W - 1);
            px565[i] = px565of(t, (t * 3) / 4, 255 - t);
        }
        px_c_poster_plain();
        const int plainColors = px_distinct(0, 0, PX_W, PX_H, set, 64);
        const int plainReds = px_distinct_codes(0, 0, PX_W, PX_H, 11, 31);
        for (int i = 0; i < PX_SCREEN; ++i) {
            const int t = (i % PX_W) * 255 / (PX_W - 1);
            px565[i] = px565of(t, (t * 3) / 4, 255 - t);
        }
        px_c_poster_dither();
        const int ditherColors = px_distinct(0, 0, PX_W, PX_H, set, 64);
        const int ditherReds = px_distinct_codes(0, 0, PX_W, PX_H, 11, 31);
        std::printf("pixelorama C census over a 240-wide luma sweep: gradient map uses %d colours (ramp has %d)"
                    " | posterise colors=%d plain %d colours / %d red codes, dithered %d colours / %d red codes\n",
                    mappedColors, pxMap.count, pxPostPlain.colors, plainColors, plainReds,
                    ditherColors, ditherReds);
        px_expect(mappedColors <= pxMap.count && mappedColors >= 2,
                  "C: a gradient map only lands on its ramp and does not draw nothing");
        px_expect(plainReds <= pxPostPlain.colors + 1 && ditherReds <= pxPostPlain.colors + 1,
                  "C: posterise stays inside its grid at both dither settings");
        px_expect(ditherColors >= plainColors,
                  "C: the dithered posterise is not a narrower picture than the plain one");

        /* The per-byte LUT against the plane pass, byte for byte, including the
         * bytes the palette does not resolve. */
        static uint8_t probe[256], out[256];
        for (int i = 0; i < 256; ++i) probe[i] = (uint8_t)i;
        vxpe_pal_gradient_map_rect(probe, out, 256, 1, 0, 0, 0, 256, 1, &pxPalMap);
        int lutDiffers = 0, staleUnchanged = 0, staleExpected = 0;
        for (int i = 0; i < 256; ++i) {
            lutDiffers += (out[i] != vxpe_pal_gradient_map_index(&pxPalMap, (uint8_t)i));
            if (i >= pxArtPal.count) { ++staleExpected; staleUnchanged += (out[i] == (uint8_t)i); }
        }
        std::printf("pixelorama C indexed census: %d entries resolved, plane pass vs per-byte LUT disagree on %d"
                    " of 256 bytes, %d stale bytes pass through unchanged\n",
                    pxPalMap.src_count, lutDiffers, staleUnchanged);
        px_expect(lutDiffers == 0, "C: the plane pass and the per-byte lookup agree");
        px_expect(staleUnchanged == staleExpected,
                  "C: bytes past the palette are left alone by both routes");
    }

    /* --- D: outline and drop shadow -------------------------------------- */
    {
        const int visibleBody = pxb_visible();
        pxTimedOnionLayers = 3;
        std::fputs("pixelorama D 24x24 masked body, ns/call: plain blit", stdout);
        const double plainNs = median_ms(px_d_plain_blit, frames) * 1e6;
        std::printf(" %.1f | outline565", plainNs);
        double ring4 = 0;
        for (int w = 1; w <= 4; w <<= 1) {
            pxOutline.width = (uint8_t)w;
            const double ns = median_ms(px_d_outline565, frames) * 1e6;
            const int side = PXB_W + 2 * w;
            std::printf(" w%d %.1f (%.2f ns/px over %dx%d)", w, ns, ns / (side * side), side, side);
            if (w == 4) ring4 = ns;
        }
        pxOutline.width = 4;
        pxOutline.brush = VXPE_OUTLINE_CIRCLE;
        const double circleNs = median_ms(px_d_outline565, frames) * 1e6;
        pxOutline.brush = VXPE_OUTLINE_SQUARE;
        const double squareNs = median_ms(px_d_outline565, frames) * 1e6;
        pxOutline.brush = VXPE_OUTLINE_DIAMOND;
        std::printf(" | brushes w4 diamond %.1f circle %.1f square %.1f\n", ring4, circleNs, squareNs);
        std::printf("pixelorama D indexed and shadow, ns/call: outline_pal %.1f | shadow565 %.1f"
                    " | shadow_pal %.1f (body covers %d of %d cells)\n",
                    median_ms(px_d_outlinepal, frames) * 1e6,
                    median_ms(px_d_shadow565, frames) * 1e6,
                    median_ms(px_d_shadowpal, frames) * 1e6, visibleBody, PXB_W * PXB_H);

        /* Census: an outside ring never touches the body's own pixels, an inside
         * ring is the only thing that does, the band grows with the width, the
         * indexed blit draws the same ring as the 565 one on the same mask, and a
         * shadow is erased wherever the body already is.
         *
         * The ring widths are compared at the same brush (w1 for the 565 and the
         * indexed arm) on purpose. Two arms of different width can differ for the
         * width and say nothing about the code path; two arms of the same width
         * that disagree would mean the palette form found a different shape. */
        const uint16_t D_BG = px565of(16, 22, 34);
        int bodyOutside = 0, ringW1 = 0, ringW4 = 0, bodyInside = 0;
        int ringPal = 0, bodyPal = 0, shadowBody = 0, shadowRing = 0, shadowTotal = 0;
        for (int arm = 0; arm < 5; ++arm) {
            px_reset_bg(D_BG);
            std::memcpy(pxBefore, px565, sizeof pxBefore);
            int changed = 0, ring = 0, body = 0;
            pxOutline.width = (arm == 1) ? 4 : 1;
            pxOutline.inside = (arm == 2) ? 1 : 0;
            pxOutline.border_only = 1;
            if (arm == 4) px_d_shadow565();
            else if (arm == 3) px_d_outlinepal();
            else px_d_outline565();
            const int pad = (arm == 4) ? 4 : 0;
            px_count_changed(PXB_X - 4, PXB_Y - 4, PXB_W + 8 + pad, PXB_H + 8 + pad,
                             &changed, &ring, &body);
            if (arm == 0) { ringW1 = ring; bodyOutside = body; }
            else if (arm == 1) { ringW4 = ring; }
            else if (arm == 2) { bodyInside = body; }
            else if (arm == 3) { ringPal = ring; bodyPal = body; }
            else { shadowBody = body; shadowRing = ring; shadowTotal = changed; }
        }
        pxOutline.inside = 0;
        pxOutline.width = 1;
        std::printf("pixelorama D census: outline w1 outside ring %d body px touched %d | w4 ring %d"
                    " | inside=1 body px touched %d | indexed ring %d body %d | shadow moved %d px,"
                    " ring %d, body px touched %d\n",
                    ringW1, bodyOutside, ringW4, bodyInside, ringPal, bodyPal,
                    shadowTotal, shadowRing, shadowBody);
        px_expect(bodyOutside == 0 && ringW1 > 0,
                  "D: an outside ring grows around the shape without eating it");
        px_expect(ringW4 > ringW1, "D: a wider brush reaches more pixels");
        px_expect(bodyInside > 0, "D: inside=1 is the arm that repaints the body");
        px_expect(ringPal == ringW1 && bodyPal == 0,
                  "D: the indexed blit draws the same ring as the 565 one, and eats no cells");
        px_expect(shadowBody == 0 && shadowRing > 0,
                  "D: a shadow is erased wherever the body already is");
    }

    /* --- E: the tolerance recolour --------------------------------------- */
    {
        VxpeReplaceColor565 wide;
        vxpe_replace_color_init(&wide, pxLayerPal.color[5], pxReplaced, 24);

        /* Both arms go through the same timed unit with the descriptor swapped by
         * the knob, so the two numbers on the line are the same loop over the same
         * surface and only the band differs. Steady state, like the blit lines:
         * the first pass writes, the ones sampled here find the band already
         * collapsed, which is the cost a game pays on the frames after a hit. */
        pxTimedTol = &pxTol;
        const double exactNs = median_ms(px_e_rect, frames) * 1e6 / PX_SCREEN;
        const double matchExactNs = median_ms(px_e_match, frames) * 1e6 / PX_CALLS;
        pxTimedTol = &wide;
        const double wideNs = median_ms(px_e_rect, frames) * 1e6 / PX_SCREEN;
        const double matchWideNs = median_ms(px_e_match, frames) * 1e6 / PX_CALLS;
        pxTimedTol = &pxTol;
        std::printf("pixelorama E full-screen 240x320 recolour, steady state: tolerance 0 %.1f ns/px"
                    " | tolerance 24 %.1f ns/px (band %d x %d x %d codes) | match helper"
                    " tolerance 0 %.2f ns/call, tolerance 24 %.2f ns/call\n",
                    exactNs, wideNs, wide.n_r, wide.n_g, wide.n_b, matchExactNs, matchWideNs);

        const double palNs = median_ms(px_e_pal_entries, frames) * 1e6 / 256;
        const double indexNs = median_ms(px_e_index_rect, frames) * 1e6 / PX_SCREEN;
        std::printf("pixelorama E indexed forms, steady state: palette recolour %.2f ns/call over %d entries"
                    " | index remap scan %.3f ns/byte over %d bytes\n",
                    palNs, pxArtPal.count, indexNs, PX_SCREEN);

        /* Census: at tolerance 0 the accepted set is exactly the pixels already
         * equal to the target; a second pass is a no-op; a wider band accepts
         * exactly the pixels its own match helper names; the palette form
         * recolours every pixel of an entry without writing one byte of plane; and
         * the index form moves exactly the bytes whose entry the band accepts. */
        px_fill_e_surface();
        std::memcpy(pxBefore, px565, sizeof pxBefore);
        vxpe2d_replace_color_rect(px565, px565, PX_W, PX_H, 0, 0, 0, PX_W, PX_H, &pxTol);
        const int exactChanged = px_changed(0, 0, PX_W, PX_H);
        int stillTarget = 0;
        for (int i = 0; i < PX_SCREEN; ++i) stillTarget += (px565[i] == pxLayerPal.color[5]);
        std::memcpy(pxBefore, px565, sizeof pxBefore);
        vxpe2d_replace_color_rect(px565, px565, PX_W, PX_H, 0, 0, 0, PX_W, PX_H, &pxTol);
        const int secondChanged = px_changed(0, 0, PX_W, PX_H);
        px_fill_e_surface();
        std::memcpy(pxBefore, px565, sizeof pxBefore);
        vxpe2d_replace_color_rect(px565, px565, PX_W, PX_H, 0, 0, 0, PX_W, PX_H, &wide);
        const int wideChanged = px_changed(0, 0, PX_W, PX_H);
        int wideExpected = 0;
        for (int i = 0; i < PX_SCREEN; ++i)
            wideExpected += vxpe_replace_color_match565(&wide, pxBefore[i]) != 0;

        px_reset_index_plane();
        int acceptedEntries = 0;
        for (int i = 0; i < pxArtPal.count; ++i)
            acceptedEntries += vxpe_replace_color_match565(&pxTolArt, pxArtPal.color[i]) != 0;
        uint32_t planeSumBefore = 0;
        for (int i = 0; i < PX_SCREEN; ++i) planeSumBefore += pxIndex[i];
        VxpePalette2D artCopy = pxArtPal;
        const int rewritten = vxpe_pal_replace_color(&artCopy, &pxTolArt);
        int entriesDiffer = 0;
        for (int i = 0; i < pxArtPal.count; ++i)
            entriesDiffer += (artCopy.color[i] != pxArtPal.color[i]);
        uint32_t planeSumAfter = 0;
        for (int i = 0; i < PX_SCREEN; ++i) planeSumAfter += pxIndex[i];

        /* The timed remap has already collapsed entry 7 onto 3 once, so the probe
         * reads the plane as the remap will find it and the expected count comes
         * from the same bytes, not from the formula that built them. */
        uint8_t planeProbe[64];
        for (int i = 0; i < 64; ++i) planeProbe[i] = pxIndex[i];
        const uint8_t planeBefore = pxIndex[0];
        int acceptedBytes = 0;
        for (int i = 0; i < 64; ++i) {
            const uint8_t b = pxIndex[i];
            acceptedBytes += (b < pxArtPal.count && b != 3 &&
                              vxpe_replace_color_match565(&pxTolArt, pxArtPal.color[b]) != 0);
        }
        vxpe_pal_replace_index_rect(pxIndex, PX_W, PX_H, 0, 0, 0, PX_W, PX_H, &pxArtPal,
                                    &pxTolArt, 0xFF, 3);
        int planeBytesMoved = 0;
        for (int i = 0; i < 64; ++i) planeBytesMoved += (pxIndex[i] != planeProbe[i]);

        std::printf("pixelorama E census: tolerance 0 accepted %d px (fixture holds %d target px),"
                    " %d target px left, second pass moved %d px | tolerance 24 accepted %d px,"
                    " band names %d | palette form rewrote %d entries of %d accepted, %d differ,"
                    " plane sum %u before and %u after | index form moved %d of the first 64 bytes,"
                    " %d of them accepted, byte 0 was %02X and is %02X\n",
                    exactChanged, pxAccepted, stillTarget, secondChanged, wideChanged, wideExpected,
                    rewritten, acceptedEntries, entriesDiffer,
                    (unsigned)planeSumBefore, (unsigned)planeSumAfter,
                    planeBytesMoved, acceptedBytes, planeBefore, pxIndex[0]);
        px_expect(exactChanged == pxAccepted && stillTarget == 0,
                  "E: tolerance 0 accepts exactly the pixels equal to the target");
        px_expect(secondChanged == 0, "E: the same recolour run twice is a no-op");
        px_expect(wideChanged == wideExpected && wideChanged >= exactChanged,
                  "E: a wider band accepts exactly the pixels its match helper names");
        px_expect(rewritten == acceptedEntries && rewritten == entriesDiffer,
                  "E: the palette form reports the entries it actually rewrote");
        px_expect(acceptedEntries > 0 && artCopy.color[3] == pxArtPal.color[3],
                  "E: the collapse target sits outside its own band");
        px_expect(planeSumBefore == planeSumAfter,
                  "E: the palette form recolours without writing a byte of plane");
        px_expect(planeBytesMoved == acceptedBytes && acceptedBytes > 0,
                  "E: the index form moves exactly the accepted bytes");
    }

    /* --- F: the cursor and onion skin ------------------------------------ */
    {
        /* Each arm starts from a fresh cursor. The once clip finishes, and a
         * finished cursor takes the early return, so sampling it from wherever the
         * previous arm left it would price the guard rather than the walk. */
        pxTimedClip = &pxClipOnce; pxTimedTag = nullptr;
        vxpe_anim_reset_at(&pxState, pxTimedClip, nullptr);
        const double onceNs = median_ms(px_f_step_reset, frames) * 1e6 / PX_CALLS;
        pxTimedClip = &pxClipCycle;
        vxpe_anim_reset_at(&pxState, pxTimedClip, nullptr);
        const double cycleNs = median_ms(px_f_step, frames) * 1e6 / PX_CALLS;
        pxTimedClip = &pxClipPing;
        vxpe_anim_reset_at(&pxState, pxTimedClip, nullptr);
        const double pingNs = median_ms(px_f_step, frames) * 1e6 / PX_CALLS;
        pxTimedClip = &pxClipCycle; pxTimedTag = &pxaTags[1];
        vxpe_anim_reset_at(&pxState, pxTimedClip, pxTimedTag);
        const double tagNs = median_ms(px_f_step, frames) * 1e6 / PX_CALLS;
        pxTimedTag = nullptr;
        pxTimedClip = &pxClipSlow;
        vxpe_anim_reset_at(&pxState, pxTimedClip, nullptr);
        const double slowNs = median_ms(px_f_step, frames) * 1e6 / PX_CALLS;
        pxTimedClip = &pxClipLegacy;
        vxpe2d_anim_reset(&pxState);
        const double legacyNs = median_ms(px_f_legacy_update, frames) * 1e6 / PX_CALLS;
        pxTimedClip = &pxClipCycle;
        vxpe2d_anim_reset(&pxState);
        const double dispatchNs = median_ms(px_f_dispatch_update, frames) * 1e6 / PX_CALLS;
        std::printf("pixelorama F cursor, ns/step at a 16 ms tick: once (reset+step) %.2f"
                    " | cycle %.2f | pingpong %.2f | cycle inside tag attack %.2f"
                    " | duration x2 %.2f\n",
                    onceNs, cycleNs, pingNs, tagNs, slowNs);
        pxTimedOnionLayers = 3;
        const double onionFillNs = median_ms(px_f_onion_fill, frames) * 1e6 / 6;
        std::printf("pixelorama F helpers, ns/call: frame_duration %.2f | legacy update %.2f"
                    " | dispatched update %.2f | onion op fill (2 x 3 layers) %.1f\n",
                    median_ms(px_f_duration, frames) * 1e6 / PX_CALLS, legacyNs, dispatchNs,
                    onionFillNs);
        px_reset_bg(px565of(14, 12, 24));
        pxTimedOnionLayers = 1;
        const double bodyOnly = median_ms(px_f_body, frames) * 1e6;
        pxTimedOnionLayers = 3;
        const double onionFrame = median_ms(px_f_onion_frame, frames) * 1e6;
        std::printf("pixelorama F one animated frame at 16x24: body only %.1f ns | body + 6 ghosts %.1f ns"
                    " (+%.1f ns per ghost)\n",
                    bodyOnly, onionFrame, (onionFrame - bodyOnly) / 6.0);

        /* Census: the three cursor shapes, the hand-off's promise that a legacy
         * clip is untouched, the period of the cycle, a tag's containment, and the
         * falloff law of every ghost layer. */
        int cursorMismatch = 0, compared = 0, containment = 0, violations = 0;
        for (int d = 0; d <= 900; d += 7) {
            VxpeAnimState viaLegacy, viaNamed;
            vxpe2d_anim_reset(&viaLegacy);
            vxpe2d_anim_reset(&viaNamed);
            vxpe2d_anim_update(&viaLegacy, &pxClipLegacy, (uint16_t)d);
            vxpe2d_anim_update(&viaNamed, &pxClipCycle, (uint16_t)d);
            ++compared;
            cursorMismatch += (viaLegacy.frame != viaNamed.frame ||
                               viaLegacy.elapsed_ms != viaNamed.elapsed_ms ||
                               viaLegacy.direction != viaNamed.direction);
        }
        {
            VxpeAnimState s;
            vxpe_anim_reset_at(&s, &pxClipCycle, &pxaTags[1]);
            for (int t = 0; t < 2000; ++t) {
                vxpe_anim_step(&s, &pxClipCycle, &pxaTags[1], 16);
                ++containment;
                violations += (s.frame < pxaTags[1].from || s.frame > pxaTags[1].to);
            }
            uint32_t period = 0;
            for (int i = pxaTags[0].from; i <= pxaTags[0].to; ++i) period += pxaDurations[i];
            VxpeAnimState p;
            vxpe_anim_reset_at(&p, &pxClipCycle, &pxaTags[0]);
            for (uint32_t ms = 0; ms < period; ms += 40) vxpe_anim_step(&p, &pxClipCycle, &pxaTags[0], 40);
            const bool backHome = (p.frame == pxaTags[0].from && p.elapsed_ms == 0 && p.finished == 0);
            std::printf("pixelorama F census: legacy vs dispatched agree on %d of %d deltas"
                        " | %d tagged steps stayed in attack [%d..%d], %d escapes"
                        " | walk period %u ms returns the cursor home: %s\n",
                        compared - cursorMismatch, compared, containment,
                        pxaTags[1].from, pxaTags[1].to, violations,
                        (unsigned)period, backHome ? "yes" : "no");
            px_expect(cursorMismatch == 0, "F: a legacy clip still plays through the dispatcher unchanged");
            px_expect(violations == 0 && containment == 2000,
                      "F: a tagged cursor never leaves its region");
            px_expect(backHome, "F: one period of a cycle returns the cursor to its origin");
        }
        /* Two different questions, so two different counts. vxpe_onion_frame answers
         * for any layer up to the table's capacity - "is there a frame that far from
         * here" - while vxpe_onion_blit additionally respects the descriptor's own
         * past/future window. With past and future at 3 and a capacity of 8, the
         * first counts every in-range neighbour and the second fills only six, and
         * a census that conflated them would have called the six a bug. */
        int alphaMismatch = 0, inRangeAll = 0, windowPast = 0, windowFuture = 0;
        for (int layer = 1; layer <= VXPE_ONION_MAX; ++layer) {
            const uint8_t a = vxpe_onion_alpha(layer, &pxOnion);
            alphaMismatch += (a != (uint8_t)(pxOnion.opacity / layer));
            inRangeAll += (vxpe_onion_frame(6, layer, 0, PXA_FRAMES) >= 0);
            inRangeAll += (vxpe_onion_frame(6, layer, 1, PXA_FRAMES) >= 0);
        }
        for (int layer = 1; layer <= pxOnion.past; ++layer) windowPast += (6 - layer >= 0);
        for (int layer = 1; layer <= pxOnion.future; ++layer)
            windowFuture += (6 + layer < PXA_FRAMES);
        VxpeBlit565 op{};
        int filledPast = 0, filledFuture = 0;
        for (int layer = 1; layer <= VXPE_ONION_MAX; ++layer) {
            filledPast += vxpe_onion_blit(&pxClipCycle, &pxOnion, 6, layer, 0, 20, 40,
                                          PXA_FW, PXA_FH, &op);
            filledFuture += vxpe_onion_blit(&pxClipCycle, &pxOnion, 6, layer, 1, 20, 40,
                                            PXA_FW, PXA_FH, &op);
        }
        std::printf("pixelorama F onion census: opacity %d over %d layers matches opacity/i on %d"
                    " | frame helper in range on %d of %d neighbours of frame 6"
                    " | window past %d future %d, blit filled %d past and %d future\n",
                    pxOnion.opacity, VXPE_ONION_MAX, VXPE_ONION_MAX - alphaMismatch, inRangeAll,
                    2 * VXPE_ONION_MAX, windowPast, windowFuture, filledPast, filledFuture);
        px_expect(alphaMismatch == 0, "F: every ghost's coverage is the falloff law opacity/i");
        px_expect(filledPast == windowPast && filledFuture == windowFuture,
                  "F: the blit fills exactly the descriptor's in-range window");
        px_expect(inRangeAll > filledPast + filledFuture,
                  "F: the frame helper answers for more layers than the window draws");
    }
    std::printf("pixelorama fixture checksum: A-F surfaces %016llX | anim sheet %d frames x %dx%d,"
                " %d tags, durations %d..%d ms\n",
                (unsigned long long)checksum(px565, PX_SCREEN), PXA_FRAMES, PXA_FW, PXA_FH,
                (int)pxClipCycle.tag_count, pxaDurations[0], pxaDurations[2]);
}
}

int main(int argc,char** argv){
    std::filesystem::create_directories("reports/graphics-benchmark");
    init_sprite();init_textures();int frames=argc>1?std::max(2,std::atoi(argv[1])):8;
    std::puts("VXPE GRAPHICS BENCHMARK (median per frame; host clock, not device FPS)");
    for(int scale=0;scale<2;++scale){width=scale?240:120;height=scale?320:160;
        animationPhase=0;double p25=median_ms(render25d_dispatch,frames);animationPhase=20;render25d();uint64_t sum25=checksum(pixels25,width*height);
        if(scale==1)write_ppm("reports/graphics-benchmark/2.5d_240x320.ppm",pixels25,width,height);
        else write_ppm("reports/graphics-benchmark/2.5d_120x160.ppm",pixels25,width,height);
        std::printf("2.5D billboards %dx%d: %.3f ms/frame; color buffer %d B; checksum %016llX\n",width,height,p25,width*height*2,(unsigned long long)sum25);
    }
    for(int scale=0;scale<2;++scale){width=scale?240:120;height=scale?320:160;animationPhase=0;
        double game=median_ms(render25d_game_dispatch,frames);animationPhase=20;render25d_game();
        if(scale==1)write_ppm("reports/graphics-benchmark/2.5d_ground_batch_240x320.ppm",pixels25,width,height);
        else write_ppm("reports/graphics-benchmark/2.5d_ground_batch_120x160.ppm",pixels25,width,height);
        std::printf("2.5D ground+batch %dx%d: %.3f ms/frame; color buffer %d B; checksum %016llX\n",width,height,game,width*height*2,(unsigned long long)checksum(pixels25,width*height));
    }
    for(int scale=0;scale<2;++scale){width=scale?240:120;height=scale?320:160;animationPhase=0;
        double mall=median_ms(render_retro_dispatch,frames);animationPhase=20;draw_retro_mall(width,height,animationPhase);
        if(scale==1)write_ppm("reports/graphics-benchmark/retro_mall_3d_240x320.ppm",pixels3d,width,height);
        else write_ppm("reports/graphics-benchmark/retro_mall_3d_120x160.ppm",pixels3d,width,height);
        std::printf("3D textured mall %dx%d: %.3f ms/frame; color+depth %d B; checksum %016llX\n",width,height,mall,width*height*4,(unsigned long long)checksum(pixels3d,width*height));
    }
    for(int scale=0;scale<2;++scale){width=scale?240:120;height=scale?320:160;useAffine=false;
        double exact=median_ms(render3d_dispatch,frames);int n=width*height;std::memcpy(exactImage,pixels3d,(size_t)n*sizeof(uint16_t));
        if(scale==1)write_ppm("reports/graphics-benchmark/3d_exact_240x320.ppm",pixels3d,width,height);
        std::printf("3D exact %dx%d: %.3f ms/frame; color+depth %d B; checksum %016llX\n",width,height,exact,n*4,(unsigned long long)checksum(pixels3d,n));
        useAffine=true;double fast=median_ms(render3d_dispatch,frames);int diff=differing_pixels(exactImage,pixels3d,n);
        if(scale==1)write_ppm("reports/graphics-benchmark/3d_affine_240x320.ppm",pixels3d,width,height);
        std::printf("3D affine %dx%d: %.3f ms/frame; speedup %.2fx; changed pixels %d/%d; checksum %016llX\n",width,height,fast,fast>0?exact/fast:0.0,diff,n,(unsigned long long)checksum(pixels3d,n));
    }
    init_action2d();
    {
        const double copy = median_ms(render_a2_tiles_copy, frames);
        const double flip = median_ms(render_a2_tiles_flip, frames);
        const double generic = median_ms(render_a2_tiles_generic, frames);
        a2Phase = 0;
        const double game = median_ms(render_action2d, frames);
        const double phys = median_ms(simulate_action2d, frames);
        a2Phase = 40; render_action2d();
        const int cols = (A2_SCROLL_X + A2_W - 1) / A2_TW - A2_SCROLL_X / A2_TW + 1;
        const int rows = (A2_SCROLL_Y + A2_H - 1) / A2_TH - A2_SCROLL_Y / A2_TH + 1;
        write_ppm("reports/graphics-benchmark/action2d_240x320.ppm", a2Fb, A2_W, A2_H);
        std::printf("action2d %dx%d-tile layer (%d px): whole-tile copy %.3f ms | 1:1 blit with flips %.3f ms | generic resample %.3f ms (copy %.2fx, 1:1 blit %.2fx)\n",
            cols, rows, cols * A2_TW * rows * A2_TH, copy, flip, generic,
            copy > 0 ? generic / copy : 0.0, flip > 0 ? generic / flip : 0.0);
        std::printf("action2d game frame 240x320 (2 tile layers + 7 masked sprites + 7 bodies + camera): %.3f ms/frame; color buffer %d B; checksum %016llX\n",
            game, A2_W * A2_H * 2, (unsigned long long)checksum(a2Fb, A2_W * A2_H));
        std::printf("action2d simulation only (1 controller + 6 steppers + camera follow/shake): %.3f ms\n", phys);
    }
    init_pixelart_fixture();
    {
        /* Each variant starts from the same mid-tone background so the blend
         * arithmetic of one measurement is not reading another's leftovers. */
        const uint16_t PA_BG = 0x4A5Au;
        const int blitFrames = frames * 8;
        pa_reset_bg(PA_BG); const double paCopyMs = median_ms(pa_b_copy, blitFrames);
        pa_reset_bg(PA_BG); pa_b_copy();
        const int invCopy = pa_invented_rect(100, 120, 16, 24, PA_BG, &paSpritePal);
        pa_reset_bg(PA_BG); const double paBlendMs = median_ms(pa_b_blend, blitFrames);
        pa_reset_bg(PA_BG); pa_b_blend();
        const int invBlend = pa_invented_rect(100, 120, 16, 24, PA_BG, &paSpritePal);
        pa_reset_bg(PA_BG); const double paDitherMs = median_ms(pa_b_dither, blitFrames);
        pa_reset_bg(PA_BG); pa_b_dither();
        const int invDither = pa_invented_rect(100, 120, 16, 24, PA_BG, &paSpritePal);
        pa_reset_bg(PA_BG); const double addBlendMs = median_ms(pa_b_add_blend, blitFrames);
        pa_reset_bg(PA_BG); const double addDitherMs = median_ms(pa_b_add_dither, blitFrames);
        pa_reset_bg(PA_BG); const double idxMs = median_ms(pa_b_indexed, blitFrames);
        pa_reset_bg(PA_BG); const double idxDitherMs = median_ms(pa_b_indexed_dither, blitFrames);
        pa_reset_bg(PA_BG); const double scaledMs = median_ms(pa_b_scaled565, blitFrames);
        std::printf("pixel-art 16x24 masked blit (384 px, steady state): opaque copy %.4f ms | alpha-136 blend %.4f ms | alpha-136 Bayer dither %.4f ms | blend is %.2fx the dithered cost\n",
            paCopyMs, paBlendMs, paDitherMs, paBlendMs / paDitherMs);
        std::printf("pixel-art blit pixels off the source palette in the 16x24 rect: copy %d | alpha-136 blended %d | alpha-136 dithered %d\n",
            invCopy, invBlend, invDither);
        std::printf("pixel-art ADD flash 16x24 at alpha 128: blended %.4f ms | dithered %.4f ms | blend is %.2fx the dithered cost\n",
            addBlendMs, addDitherMs, addBlendMs / addDitherMs);
        std::printf("indexed vs 565 blit (identical pixels): indexed %.4f ms | indexed+dither %.4f ms | 565 copy %.4f ms | 565 rescaled to 48x72 %.4f ms\n",
            idxMs, idxDitherMs, paCopyMs, scaledMs);
        std::printf("art footprint, 2-frame 32x24 character: RGB565 plane %d B | indexed plane %d B | shared 1-bit mask %d B | palette %d entries x 2 B\n",
            (int)sizeof(a2CharPx), (int)sizeof(paIndex), (int)sizeof(a2CharMask), paSpritePal.count);

        /* The fade is measured over real art rather than a flat wash, because on
         * a flat wash both paths produce two colours and the difference the
         * technique is about disappears. */
        static uint16_t paRef[A2_W * A2_H];
        pa_reset_bg(PA_BG); const double oBlend = median_ms(pa_o_blend, frames);
        pa_g_blend();
        std::memcpy(paRef, paFb, sizeof(paRef));
        pa_o_blend();
        const int blendInvented = pa_invented(paRef, paFadeColor);
        write_ppm("reports/graphics-benchmark/pixelart_fade_blended.ppm", paFb, A2_W, A2_H);
        pa_reset_bg(PA_BG); const double oDither = median_ms(pa_o_dither, frames);
        pa_g_blend();
        std::memcpy(paRef, paFb, sizeof(paRef));
        pa_o_dither();
        const int ditherInvented = pa_invented(paRef, paFadeColor);
        std::printf("full-screen 240x320 dusk fade over a sky gradient at alpha 136: blended %.3f ms invents %d pixel colours | dithered %.3f ms invents %d | blend is %.2fx the dithered cost\n",
            oBlend, blendInvented, oDither, ditherInvented, oBlend / oDither);
        write_ppm("reports/graphics-benchmark/pixelart_fade_dithered.ppm", paFb, A2_W, A2_H);

        pa_reset_bg(PA_BG); const double gBlend = median_ms(pa_g_blend, frames);
        pa_reset_bg(PA_BG); const double gDither = median_ms(pa_g_dither, frames);
        write_ppm("reports/graphics-benchmark/pixelart_sky_dithered.ppm", paFb, A2_W, A2_H);
        std::printf("full-screen 240x320 sky gradient: plain %.3f ms | Bayer-dithered %.3f ms (+%.1f%%)\n",
            gBlend, gDither, gBlend > 0 ? (gDither / gBlend - 1.0) * 100.0 : 0.0);

        const double lockNoCache = pa_bench_lock(0);
        const double lockCold = pa_bench_lock(1);
        const double lockColdDither = pa_bench_lock(2);
        pa_g_blend();
        vxpe_pal_lock_rect(&paBig, &paCache, paFb, A2_W, A2_H, 0, 0, A2_W, A2_H);
        const double lockWarm = median_ms(pa_l_warm, frames);
        const double lockWarmDither = median_ms(pa_l_warm_dither, frames);
        std::printf("palette lock 240x320 onto %d entries, off-palette field, one pass: no cache %.3f ms = %.1f ns/px | cache reset per pass %.3f ms = %.1f ns/px | dithered, cache reset per pass %.3f ms = %.1f ns/px\n",
            paBig.count, lockNoCache, lockNoCache * 1e6 / (A2_W * A2_H),
            lockCold, lockCold * 1e6 / (A2_W * A2_H),
            lockColdDither, lockColdDither * 1e6 / (A2_W * A2_H));
        std::printf("palette lock 240x320, warm cache on already-locked art, per pass: plain %.3f ms | dithered %.3f ms\n",
            lockWarm, lockWarmDither);

        const double mapFloor = median_ms(pa_m_floor, frames);
        const double mapQ8 = median_ms(pa_m_q8, frames);
        const double walkTick = median_ms(pa_m_walker, frames);
        const double rampMs = median_ms(pa_m_ramp, frames);
        const double quantMs = median_ms(pa_m_quantise, frames);
        vxpe_pal_cache_reset(&paCache);
        pa_m_quantise_cached();
        const double quantCachedMs = median_ms(pa_m_quantise_cached, frames);
        std::printf("camera mapping per sprite call (%d calls/unit): integer floor %.1f ns | Q8 round-once %.1f ns\n",
            PA_MAP_UNITS, mapFloor * 1e6 / PA_MAP_UNITS, mapQ8 * 1e6 / PA_MAP_UNITS);
        std::printf("subpixel walker tick: %.1f ns | 32-step hue-drifted ramp: %.1f us | atlas quantise 768 px onto %d entries: uncached %.3f ms, cached %.3f ms\n",
            walkTick * 1e6 / PA_MAP_UNITS, rampMs * 1000.0 / PA_RAMP_UNITS, paBig.count,
            quantMs, quantCachedMs);
        pa_reset_bg(PA_BG); pa_b_dither(); pa_b_indexed();
        write_ppm("reports/graphics-benchmark/pixelart_blit.ppm", paFb, A2_W, A2_H);
        std::printf("pixel-art fixture checksum (dithered blit + indexed blit over %04X): %016llX\n",
            PA_BG, (unsigned long long)checksum(paFb, A2_W * A2_H));
    }
    init_pixelorama_fixture();
    pixelorama_report(frames);
    width=240;height=320;uint64_t firstFrame=0,lastFrame=0;
    for(int frame=0;frame<8;++frame){int phase=frame*8;draw_retro_mall(width,height,phase);uint64_t hash=checksum(pixels3d,width*height);
        if(frame==0)firstFrame=hash;if(frame==7)lastFrame=hash;
        char path[96];std::snprintf(path,sizeof(path),"reports/graphics-benchmark/retro_mall_motion_%02d.ppm",frame);
        write_ppm(path,pixels3d,width,height);
    }
    if(firstFrame==lastFrame){std::fputs("camera/water/fish frame sequence did not animate\n",stderr);return 2;}
    /* The pixelorama censuses are assertions, not commentary. A benchmark that
     * prints a wrong count and exits 0 is worse than one that fails, because the
     * harness records the log as a pass. */
    if(pxSelfChecks){
        std::printf("pixelorama census failures: %d\n", pxSelfChecks);
        return 3;
    }
    return 0;
}
