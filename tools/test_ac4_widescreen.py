"""Exercise the actual widescreen HUD code with synthetic GS draws."""
from pathlib import Path
import subprocess
import tempfile
from test_support import compiler_environment

root = Path(__file__).resolve().parents[1]
src = (root/'runtime/src/ps2_gs.c').read_text()
start = src.index('static float ws_area;')
end = src.index('static void vk_triangle_draw(', start)
prelude = r'''
#include "ps2_hud.h"
#include "ps2_vk.h"
#include "ps2_settings.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
ps2_settings ps2_cfg;
int ps2_gif_path = 2;
u32 ps2_gs_frame_count, gs_prim;
u64 gs_stat_ws_hud, gs_stat_ws_cue, gs_stat_hud;
enum { GS_HUD = PS2_HUD_NOTE };
static u64 gs_reg[128], gs_offset;
static u64 xyoff_reg(void) { return gs_offset; }
#define PSM_T8H 27
#define PSM_T4HL 36
#define PSM_T4HH 44
static u64 texture_reg;
float ps2_vk_game_aspect(void) { return ps2_cfg.widescreen ? 16.0f/9.0f : 4.0f/3.0f; }
u64 ps2_kernel_vblank_count(void) { return ps2_gs_frame_count; }
void ps2_log(const char *fmt, ...) { (void)fmt; }
u64 tex0_reg(void) { return texture_reg; }
static int sprite_clamp_axis(float a,float b,float c,float d,u32 *e) { return 0; }
'''
test = r'''
static void draw(float x, float y, float w, float h, float z, int red, int textured) {
    ps2_vk_state st = {0};
    st.fb_w=512; st.fb_h=448; st.tme=textured; st.fst=1;
    st.scissor[1]=511; st.scissor[3]=447;
    ps2_vk_vertex v[6] = {0};
    for(int k=0;k<6;k++) { v[k].x=x; v[k].y=y; v[k].z=z;
        v[k].r=255; v[k].g=red?0:255; }
    v[2].x=v[5].x=x+w; v[1].y=v[2].y=v[5].y=y+h;
    ws_hud(&st,v,6);
    if(z==0 && w<100) {
        float expected=256.5f+(x-256.5f)*0.75f;
        assert(fabsf(v[0].x-expected)<0.001f);
        assert(fabsf((v[2].x-v[0].x)-w*0.75f)<0.001f);
    }
}
int main(void) {
    ps2_cfg.widescreen=1; ps2_cfg.hud_layout=PS2_HUD_EDGES;
    ps2_gs_frame_count=100;
    /* Red selection rectangles and white cells must use the same transform. */
    for(int i=0;i<3;i++) { draw(120+i*100,170,16,16,0,1,0);
        draw(120+i*100,170,16,16,0,0,1); }
    draw(0,0,400,400,0,0,1); assert(ps2_gs_ws_pillar(640));
    assert(!ps2_gs_ws_pillar(512));
    /* A paused mission can draw enough Z-zero overlays to trigger the old
       menu heuristic, but its flight HUD keeps the world full width. */
    ps2_gs_frame_count=101; draw(20,20,40,12,1,0,1);
    draw(0,0,400,400,0,0,1); assert(!ps2_gs_ws_pillar(512));
    ps2_gs_frame_count=102; assert(!ps2_gs_ws_pillar(512));
    /* A real menu without flight glyphs can pillarbox again. */
    ps2_gs_frame_count=103; draw(0,0,400,400,0,0,1);
    assert(ps2_gs_ws_pillar(640));
    assert(!ps2_gs_ws_pillar(512)); /* flight with absent/stale HUD markers */
    ps2_gs_frame_count=116; assert(!ps2_gs_ws_pillar(640));
    {
        /* Mission objectives uses a 512-column display. Its blue scan is a
           full-width PSMT8 sprite, while the background uses narrower tiles. */
        ps2_vk_state scan={0}; scan.fb_w=512; scan.fb_h=448;
        scan.tme=scan.fst=1;
        scan.scissor[1]=511; scan.scissor[3]=447;
        ps2_vk_vertex band[6]={{0}};
        band[0].y=158.9f; band[2].x=512; band[2].y=272.9f;
        texture_reg=0x2007D082A9307E90ull;
        ws_hud(&scan,band,6);
        assert(fabsf(band[0].x-64.125f)<0.001f);
        assert(fabsf(band[2].x-448.125f)<0.001f);
        assert(scan.scissor[0]==64 && scan.scissor[1]==447);
        assert(!ps2_gs_ws_pillar(512)); /* Never mask flight at presentation. */
        /* Clears and framebuffer copies must still cover the full display. */
        for(int copy=0;copy<2;copy++) {
            scan.tme=copy; scan.tex_rt=copy;
            band[0].x=0; band[2].x=512;
            ws_hud(&scan,band,6);
            assert(band[0].x==0 && band[2].x==512);
        }
        texture_reg=0;
    }
    {
        ps2_vk_state feedback={0}; feedback.fb_w=512; feedback.fb_h=448;
        feedback.tme=feedback.fst=1;
        ps2_vk_vertex strip[6]={{0}};
        strip[2].x=44; strip[0].y=181.25f; strip[2].y=448.5f;
        /* The recorded down-view haze strip has no direct RT binding.
           Its PSMT8H source still describes framebuffer feedback, not UI. */
        unsigned formats[3]={PSM_T8H,PSM_T4HL,PSM_T4HH};
        for(int k=0;k<3;k++) {
            texture_reg=(u64)formats[k]<<20;
            ws_hud(&feedback,strip,6);
            assert(strip[0].x==0 && strip[2].x==44);
        }
        texture_reg=0;
    }
    {
        ps2_vk_state st={0}; st.fb_w=640; st.fb_h=448;
        st.scissor[1]=639; st.scissor[3]=447;
        ps2_vk_vertex line[2]={{0}};
        line[0].x=line[1].x=185.5f; line[0].y=0.5f; line[1].y=448.5f;
        ws_hud(&st,line,2);
        float expected=320.5f+(185.5f-320.5f)*0.75f;
        assert(fabsf(line[0].x-expected)<0.001f && line[1].x==line[0].x);
        assert(line[1].y==448.5f);
        /* The horizontal guide is squeezed into the same menu viewport. */
        line[0].x=0; line[1].x=640; line[0].y=line[1].y=200;
        ws_hud(&st,line,2);
        assert(fabsf(line[0].x-80.125f)<0.001f);
        assert(fabsf(line[1].x-560.125f)<0.001f && line[0].y==200);
        /* A full-height clear strip must retain its original coverage. */
        ps2_vk_vertex clear[6]={{0}}; clear[2].x=64; clear[2].y=448;
        ws_hud(&st,clear,6); assert(clear[0].x==0 && clear[2].x==64);
    }
    {
        /* The hangar goes on at the sides of a wide screen, and what the menu lays over all of it does so too.
           Its pattern, 16 texels that repeat in strips of 64 columns, stays where it is in the middle. */
        ps2_vk_state st={0}; st.fb_w=640; st.fb_h=448; st.tme=st.fst=1; st.tex_w=st.tex_h=16;
        st.scissor[1]=639; st.scissor[3]=447;
        for(int scene=0;scene<2;scene++) {
            ps2_gs_frame_count=300+scene*10;
            if(scene) {
                ps2_vk_vertex wall[3]={{0}};
                ps2_gif_path=1;
                for(int side=0;side<2;side++) {     /* one side alone is not enough */
                    for(int k=0;k<3;k++) { wall[k].x=side?600+k*10:-40+k*30; wall[k].z=0.3f; }
                    if(side) {
                        ps2_vk_vertex half[6]={{0}};
                        texture_reg=0x2007D02511407E80ull; ps2_gif_path=2;
                        half[2].x=half[2].s=64; half[2].y=half[2].t=448.5f;
                        ws_hud(&st,half,6); assert(fabsf(half[0].x-80.125f)<0.001f);
                        st.scissor[0]=0; st.scissor[1]=639; ps2_gif_path=1;
                    }
                    ws_hud(&st,wall,3); assert(wall[0].x==(side?600:-40));
                }
                ps2_gif_path=2;
            }
            texture_reg=0x2007D02511407E80ull;
            for(int i=0;i<10;i++) {
                ps2_vk_vertex strip[6]={{0}};
                for(int k=0;k<6;k++) { int right=k==1||k==2||k==4, low=k==2||k==4||k==5;
                    strip[k].x=64.0f*(i+right); strip[k].s=64.0f*right; strip[k].y=0.5f+448*low; strip[k].t=0.5f+448*low; }
                ws_hud(&st,strip,6);
                /* where the first corner's texel lies in the picture, 0 to 16 */
                float x=strip[0].x, per=(strip[2].s-strip[0].s)/(strip[2].x-strip[0].x);
                float at=320.5f+(64.0f*i-320.5f)*0.75f, texel=strip[0].s+(at-x)*per;
                assert(fabsf(per-4.0f/3.0f)<0.0001f);
                assert(fabsf(texel-16.0f*floorf(texel/16.0f+0.5f))<0.01f);
                assert(scene ? x==64.0f*i && strip[2].x==64.0f*(i+1) : fabsf(x-at)<0.001f);
                assert(strip[0].y==0.5f && strip[2].y==448.5f);
                st.scissor[0]=0; st.scissor[1]=639;
            }
            texture_reg=0x2007D082A9307E90ull;
            ps2_vk_vertex band[6]={{0}}, guide[2]={{0}};
            band[0].y=200; band[2].x=640; band[2].y=314;
            ws_hud(&st,band,6);
            assert(scene ? band[0].x==0 && band[2].x==640 : fabsf(band[0].x-80.125f)<0.001f);
            st.scissor[0]=0; st.scissor[1]=639; st.tme=0;
            guide[1].x=640; guide[0].y=guide[1].y=200;
            ws_hud(&st,guide,2);
            assert(scene ? guide[0].x==0 && guide[1].x==640 : fabsf(guide[0].x-80.125f)<0.001f);
            guide[0].x=guide[1].x=185.5f; guide[0].y=0.5f; guide[1].y=448.5f;     /* it goes with the menu's selector */
            ws_hud(&st,guide,2);
            assert(fabsf(guide[0].x-219.25f)<0.001f && guide[1].x==guide[0].x);
            st.scissor[0]=0; st.scissor[1]=639; st.tme=1;
        }
        texture_reg=0;
    }
    {
        /* The opening's cloud layer: a rotated quad larger than the screen, as
           two triangles. One half spans the screen and the other does not;
           both must keep their coverage and their shared diagonal. */
        ps2_vk_state cloud={0}; cloud.fb_w=512; cloud.fb_h=448; cloud.tme=1;
        const float q[4][2]={{-226,-28},{444,-263},{58,477},{289,-194}};
        const int half[3][3]={{0,1,2},{1,2,3},{0,2,3}};
        for(int h=0;h<3;h++) {
            ps2_vk_vertex t[3]={{0}};
            cloud.scissor[0]=0; cloud.scissor[1]=511; cloud.scissor[3]=447;
            for(int k=0;k<3;k++) { t[k].x=q[half[h][k]][0]; t[k].y=q[half[h][k]][1]; }
            ws_hud(&cloud,t,3);
            for(int k=0;k<3;k++) assert(t[k].x==q[half[h][k]][0]);
            assert(cloud.scissor[0]==0 && cloud.scissor[1]==511);
        }
        /* Title text is drawn with triangles too, and still keeps its shape. */
        ps2_vk_vertex word[3]={{0}};
        word[0].x=56; word[1].x=456; word[2].x=56;
        word[0].y=word[1].y=200; word[2].y=216;
        ws_hud(&cloud,word,3);
        assert(fabsf(word[1].x-word[0].x-300.0f)<0.001f);
    }
    /* Recorded seeker cell from the user capture. The diamond must share
       the target box's projection even over captions, warnings and corners. */
    for(int row=0;row<3;row++) for(int side=0;side<3;side++) {
        ps2_vk_state cue={0}; cue.fb_w=512; cue.fb_h=448;
        cue.tme=cue.fst=1; cue.tex_w=cue.tex_h=256;
        cue.scissor[1]=511; cue.scissor[3]=447;
        ps2_vk_vertex diamond[6]={{0}};
        float x=20+side*200, y=32+row*160;
        for(int k=0;k<6;k++) {
            diamond[k].x=x; diamond[k].y=y; diamond[k].z=1;
            diamond[k].r=255; diamond[k].s=212; diamond[k].t=176;
        }
        diamond[2].x=x+16; diamond[2].s=228;
        diamond[2].y=y+18; diamond[2].t=192;
        assert(ws_seeker_sprite(&cue,diamond,6));
        ws_hud(&cue,diamond,6);
        assert(diamond[0].x==x && diamond[2].x==x+16);
        /* Same artwork in a Z-zero menu must still scale with that menu. */
        for(int k=0;k<6;k++) diamond[k].z=0;
        assert(!ws_seeker_sprite(&cue,diamond,6));
        ws_hud(&cue,diamond,6);
        assert(fabsf(diamond[0].x-(256.5f+(x-256.5f)*0.75f))<0.001f);
        /* A red caption from another page is not a seeker. */
        cue.tex_w=64; cue.tex_h=16;
        for(int k=0;k<6;k++) diamond[k].z=1;
        assert(!ws_seeker_sprite(&cue,diamond,6));
    }
    /* The flight HUD leaves notes about its parts (ps2_hud.h): each goes by its note alone, nothing
       is guessed from where it is drawn.  One at the left edge, the point it shrinks around at 36.5, 72.5. */
    for(int wide=0;wide<2;wide++) for(int stretched=0;stretched<2;stretched++) {
        float by=wide && !stretched ? 0.75f : 1.0f;
        ps2_vk_state st={0}; st.fb_w=512; st.fb_h=448; st.tme=st.fst=st.tex_point=1;
        ps2_vk_vertex v[6]={{0}};
        ps2_cfg.widescreen=wide; ps2_cfg.hud_layout=stretched ? PS2_HUD_STRETCHED : PS2_HUD_EDGES;
        gs_offset=0x7000ull<<32 | 0x7000;
        gs_reg[GS_HUD]=ps2_hud_write(&(ps2_hud_note){.x=0x7000+36*16,.y=0x7000+72*16,.still=0x7000+16*16,.size=PS2_HUD_SIZE});
        ps2_gs_frame_count=200+wide*2+stretched;
        for(int k=0;k<6;k++) { v[k].x=20.5f; v[k].y=60.2f; v[k].z=1; v[k].round_uv=PS2_VK_RUV_CLAMP|1; }
        v[2].x=v[5].x=28.5f; v[1].y=v[2].y=v[5].y=70.2f; v[1].t=v[2].t=v[5].t=10;
        ws_hud(&st,v,6);
        float left=16.5f+(36.5f+(20.5f-36.5f)*PS2_HUD_SIZE-16.5f)*by;
        assert(fabsf(v[0].x-left)<0.02f && fabsf(v[2].x-v[0].x-8*PS2_HUD_SIZE*by)<0.02f);
        /* its rows were put on the game's pixels first: 60.2 to 70.2 covers rows 60 to 69 */
        assert(fabsf(v[0].y-(72.5f+(60-72.5f)*PS2_HUD_SIZE))<0.02f);
        assert(fabsf(v[1].y-v[0].y-10*PS2_HUD_SIZE)<0.02f && fabsf(v[1].t-v[0].t-10)<0.001f);
        assert(!st.tex_point && v[0].round_uv==PS2_VK_RUV_CLAMP);
        assert(!ps2_gs_ws_pillar(640));
        /* What VU1 draws has nothing to do with it, and a line between two points of the world stays. */
        ps2_gif_path=1; v[0].x=20.5f; ws_hud(&st,v,2); assert(v[0].x==20.5f); ps2_gif_path=2;
        gs_reg[GS_HUD]=ps2_hud_write(&(ps2_hud_note){.size=PS2_HUD_SIZE,.placed=1});
        ws_hud(&st,v,2); assert(v[0].x==20.5f);
        gs_reg[GS_HUD]=0;
    }
    /* The pause menu and what opens from it are marked as a window: one thing in the middle, though the last letters
       of CANCEL stand where the weapons do, the border of their box as well, and the red bar at ON or OFF is as
       large as a mark at a target.  Recorded places. */
    ps2_cfg.widescreen=1; ps2_cfg.hud_layout=PS2_HUD_EDGES;
    {
        const struct { float x0,x1,y0,y1; int n,textured,red; } part[]={
            {348,359,345.5f,353.5f,6,1,0}, {381,392,345.5f,353.5f,6,1,0}, {403,414,345.5f,353.5f,6,1,0},
            {434.5f,434.5f,337.5f,360.5f,2,0,0}, {328.5f,434.5f,360.5f,360.5f,2,0,0},
            {328,402,337.5f,360.5f,6,0,1}, {328,402,361.5f,384.5f,6,0,1}, {402.5f,402.5f,385.5f,408.5f,2,0,0} };
        gs_reg[GS_HUD]=PS2_HUD_WINDOW;
        for(unsigned i=0;i<sizeof part/sizeof *part;i++) {
            ps2_vk_state st={0}; st.fb_w=512; st.fb_h=448; st.tme=st.fst=part[i].textured;
            st.scissor[1]=511; st.scissor[3]=447;
            ps2_vk_vertex v[6]={{0}};
            for(int k=0;k<part[i].n;k++) {
                v[k].x=k?part[i].x1:part[i].x0; v[k].y=k?part[i].y1:part[i].y0; v[k].z=1;
                v[k].r=part[i].red?236:0; v[k].g=part[i].red?107:0; }
            ws_hud(&st,v,part[i].n);
            assert(fabsf(v[0].x-(256.5f+(part[i].x0-256.5f)*0.75f))<0.001f);
            assert(fabsf(v[1].x-(256.5f+(part[i].x1-256.5f)*0.75f))<0.001f);
            assert(v[0].y==part[i].y0 && v[1].y==part[i].y1);
        }
        gs_reg[GS_HUD]=0;
        /* the picture of the aircraft in front of that menu stays at the right edge */
        ps2_vk_state st={0}; st.fb_w=512; st.fb_h=448; st.tme=st.fst=1; st.scissor[1]=511; st.scissor[3]=447;
        ps2_vk_vertex v[6]={{0}};
        for(int k=0;k<6;k++) { v[k].x=k?460:412; v[k].y=k?420.5f:372.5f; v[k].z=1; v[k].g=128; }
        ws_hud(&st,v,6);
        assert(fabsf(v[0].x-437)<0.001f && fabsf(v[1].x-473)<0.001f);
    }
    ps2_cfg.hud_layout=PS2_HUD_EDGES;
    ps2_cfg.widescreen=0;
    ps2_vk_state st={0}; st.fb_w=512; st.fb_h=448;
    ps2_vk_vertex v[2]={{0}}; v[0].x=120; v[1].x=140;
    ws_hud(&st,v,2); assert(v[0].x==120 && v[1].x==140);
    puts("PASS: menu highlights/cells/guides agree; objectives scan stays centered; clears/copies unchanged; opening clouds cover the screen; 512-column flight cannot pillarbox without HUD; menu/fade expiry; seeker follows target across caption/warning/corner rows; captions stay distinct; flight HUD parts shrink around their own points; pause menu whole; widescreen-off unchanged");
}
'''
compiler, env = compiler_environment()
with tempfile.TemporaryDirectory() as tmp:
    tmp=Path(tmp); c=tmp/'test.c'; exe=tmp/'test.exe'
    c.write_text(prelude+src[start:end]+test)
    subprocess.run([compiler,'-std=gnu2x','-O2',
                    '-I'+str(root/'runtime/include'),str(c),
                    str(root/'runtime/src/ps2_hud.c'),'-lm','-o',str(exe)],check=True,env=env)
    subprocess.run([str(exe)],check=True,env=env)
