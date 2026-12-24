// Draws screens of the box on the PC with the real LVGL and the real page code, and replays quick swipes.
// Never add steps here that the firmware does not do itself (an extra layout update once hid a black screen).
#include <initializer_list>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "lvgl.h"
#include "SettingsUI.hpp"
extern "C" {
#include "box_lang.h"
const char *cfg_lang(void) { const char *l = getenv("KISTE_LANG"); return l ? l : "en"; }
#include "tiles_view.h"
#include "server_view.h"
#include "meeting_view.h"
#include "swipe.h"
}
#include "touch_queue.h"
LV_IMG_DECLARE(wifi_1);LV_IMG_DECLARE(wifi_4);LV_IMG_DECLARE(logo);
using namespace esp_brookesia::apps;
static uint8_t fb[480*480*4]; static uint32_t T=1000;
static int bad;
static void shot(const char*n,int least=2000){for(int i=0;i<5;i++){T+=20;lv_timer_handler();}lv_refr_now(NULL);FILE*f=fopen(n,"wb");fprintf(f,"P6 480 480 255\n");for(int i=0;i<480*480;i++){fputc(fb[i*4+2],f);fputc(fb[i*4+1],f);fputc(fb[i*4],f);}fclose(f);int lit=0;for(int i=0;i<480*480;i++)lit+=fb[i*4]>20||fb[i*4+1]>20||fb[i*4+2]>20;if(lit<least){printf("%s: black\n",n);bad=1;}}
static lv_obj_t*fresh(){lv_obj_t*s=lv_obj_create(NULL);lv_screen_load(s);ui_set_background(s);lv_obj_remove_flag(s,LV_OBJ_FLAG_SCROLLABLE);return s;}
// --- swipe
static touch_queue_t q; static bool queued; static touch_point_t live; static int opened; static lv_point_t down; static bool no_tap; static int kinds[4];
static void rd(lv_indev_t*,lv_indev_data_t*d){ touch_point_t p; bool f=false,m=false; if(queued)m=touch_get(&q,T,&p,&f); else { static touch_point_t seen; if(live.down) seen=live; seen.down=live.down; p=seen; } d->point.x=p.x;d->point.y=p.y;d->state=p.down?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;d->continue_reading=m; if(f)d->timestamp=T-(T-p.ms);}
static void ic(lv_event_t*e){lv_indev_t*i=lv_indev_active();lv_point_t p;lv_indev_get_point(i,&p);auto c=lv_event_get_code(e);if(c==LV_EVENT_PRESSED){down=p;no_tap=false;}else if(c==LV_EVENT_RELEASED){auto k=touch_kind(p.x-down.x,p.y-down.y);kinds[k]++;no_tap=k!=TOUCH_TAP;}else if((c==LV_EVENT_CLICKED||c==LV_EVENT_SHORT_CLICKED)&&no_tap)lv_indev_stop_processing(i);}
int main(){
 lv_init();lv_tick_set_cb([]()->uint32_t{return T;});auto*d=lv_display_create(480,480);lv_display_set_flush_cb(d,[](lv_display_t*x,const lv_area_t*,uint8_t*){lv_display_flush_ready(x);});
 lv_display_set_buffers(d,fb,NULL,sizeof fb,LV_DISPLAY_RENDER_MODE_DIRECT);
 ui_theme_use(getenv("KISTE_DESIGN"));
 lv_obj_t*r=fresh();auto*p=settings_ui::create_page(r);int i=0;
 settings_ui::add_home_card(p,i++,LV_SYMBOL_WIFI,tr("Wi-Fi"),tr("Connected"),nullptr);settings_ui::add_home_card(p,i++,ui_place_symbol(2),tr("Server"),"Office Mac",nullptr);settings_ui::add_home_card(p,i++,LV_SYMBOL_EDIT,tr("Setup"),tr("Wi-Fi, server"),nullptr);settings_ui::add_home_card(p,i++,LV_SYMBOL_VOLUME_MAX,tr("Sound"),"60%",nullptr);settings_ui::add_home_card(p,i++,"\xEF\x86\x85",tr("Display"),"80%",nullptr);settings_ui::add_home_card(p,i++,LV_SYMBOL_BATTERY_FULL,tr("Battery"),"82%",nullptr);settings_ui::add_home_card(p,i++,LV_SYMBOL_SD_CARD,tr("Storage"),tr("microSD card"),nullptr);settings_ui::add_home_card(p,i++,"\xEF\x81\x9A",tr("About"),tr("Version"),nullptr);shot("a.ppm");
 r=fresh();p=settings_ui::create_page(r);lv_style_t a,b,c,e;settings_ui::init_list_styles(a,b,c,e);auto*l=settings_ui::create_content_list(p);lv_obj_add_style(l,&a,0);settings_ui::add_section(l,tr("Battery"),c);settings_ui::add_info_row(l,LV_SYMBOL_BATTERY_FULL,tr("Level"),"82%",b);settings_ui::add_info_row(l,nullptr,tr("State"),tr("Charging"),b);settings_ui::add_section(l,tr("Card"),c);settings_ui::add_info_row(l,LV_SYMBOL_SD_CARD,tr("Status"),tr("Ready"),b);shot("battery.ppm");
 for(auto*im:{&wifi_1,&wifi_4,&logo}){auto*o=lv_image_create(p);if(im!=&logo){lv_obj_set_style_image_recolor(o,lv_color_hex(UI_FG),0);lv_obj_set_style_image_recolor_opa(o,LV_OPA_COVER,0);}lv_image_set_src(o,im);lv_obj_align(o,LV_ALIGN_BOTTOM_LEFT,30+(im==&wifi_4?80:im==&logo?160:0),-20);} shot("icons.ppm"); r=fresh();settings_ui::create_confirmation(r,tr("Remove this Wi-Fi?"),tr("The Kiste forgets this Wi-Fi and its password. To connect again, tap it in the list and enter the password."),tr("Remove"),nullptr,nullptr);shot("b.ppm");
 r=fresh();p=settings_ui::create_page(r);l=settings_ui::create_content_list(p);lv_obj_add_style(l,&a,0);settings_ui::add_section(l,tr("Design"),c);for(int n=0;ui_theme_at(n);n++)settings_ui::add_design_row(l,ui_theme_at(n),ui_theme_at(n)==ui_theme(),b,e);settings_ui::add_section(l,tr("Battery"),c);settings_ui::add_info_row(l,LV_SYMBOL_BATTERY_FULL,tr("Level"),"82%",b);shot("e.ppm");
 r=fresh();server_view_create(r,[](int){});server_row_t w[4]={{1,"Home","",UI_OK,1,false},{2,"Office Mac","",UI_BAD,2,true},{3,"Long server name ä","",UI_DIM,3,false},{4,"Four","",UI_DIM,0,false}};{int j=0;for(auto*t:{tr("reachable"),tr("not reachable"),tr("through WireGuard"),tr("checking …")})strcpy(w[j++].state,t);}server_view_set(w,4,"");shot("c.ppm");
 r=fresh();home_tile_t t={LV_SYMBOL_HOME,"Server",[](void*){},0,NULL,NULL};tiles_add(&t);if(tiles_pages()||tiles_first()==nullptr){fprintf(stderr,"the first tile belongs to the start page only  WRONG\n");return 1;}t={LV_SYMBOL_HOME,"My app",[](void*){},0,[](char*o,size_t n){snprintf(o,n,"Office Mac\n%s",tr("reachable"));},[]()->const char*{return ui_place_symbol(2);}};tiles_add(&t);tiles_create(r);tiles_show(1);shot("d.ppm");
 r=fresh();auto*k=lv_obj_create(r);lv_obj_set_size(k,432,168);lv_obj_set_pos(k,24,66);lv_obj_add_event_cb(k,[](lv_event_t*){opened++;},LV_EVENT_CLICKED,0);
 lv_obj_update_layout(r); auto*in=lv_indev_create();lv_indev_set_type(in,LV_INDEV_TYPE_POINTER);lv_indev_set_read_cb(in,rd);lv_indev_add_event_cb(in,ic,LV_EVENT_ALL,0);
 for(int mode=0;mode<2;mode++){queued=mode;opened=0;q=touch_queue_t{};memset(kinds,0,sizeof kinds);
  for(int n=0;n<50;n++){ // 120 ms swipe of 250 px; LVGL reads once at the start and then draws for 200 ms
   uint32_t t0=T; auto step=[&](int ms){T=t0+ms;bool dn=ms<120;int x=350-ms*250/120;if(dn){live={(int16_t)x,150,true,ms==0,T};touch_put(&q,true,x,150,T);}else{live.down=false;touch_put(&q,false,0,0,T);}};
   step(0);lv_indev_read(in);for(int ms=10;ms<=120;ms+=10)step(ms);T=t0+200;lv_indev_read(in);T+=300;lv_indev_read(in);}
  if(mode&&(opened||kinds[TOUCH_LEFT]!=50))bad=1;printf("%s: 50 fast swipes -> app opened %d, left %d, taps %d\n",mode?"new":"old",opened,kinds[TOUCH_LEFT],kinds[TOUCH_TAP]);}
 opened=0;for(int n=0;n<50;n++){touch_put(&q,true,200,150,T);T+=80;touch_put(&q,false,0,0,T);T+=60;lv_indev_read(in);T+=300;}if(opened!=50)bad=1;printf("new: 50 taps -> opened %d\n",opened);
 // --- meeting: a tap starts it, only holding the button for 2 s ends it
 static int starts,stops,leaves; r=fresh();meeting_view_create(r,[]{starts++;},[]{stops++;},[]{leaves++;});meeting_view_t m={};m.battery=82;m.note=tr("Records until you stop it, also without Wi-Fi");
 auto finger=[&](int ms,int x=240,int y=264){touch_put(&q,true,x,y,T);for(int k=0;k<ms;k+=100){T+=100;lv_indev_read(in);meeting_view_set(&m);}touch_put(&q,false,0,0,T);T+=60;lv_indev_read(in);T+=300;lv_indev_read(in);meeting_view_set(&m);};
 meeting_view_set(&m);shot("m1.ppm");finger(100);bool ok=starts==1&&!stops;finger(100,40,40);ok=ok&&leaves==1&&starts==1;
 m.recording=true;m.seconds=3845;m.level=60;m.note=tr("Hold for 2 seconds to stop");finger(100);finger(1500);finger(100,40,40);ok=ok&&starts==1&&!stops&&leaves==1;
 touch_put(&q,true,240,264,T);for(int k=0;k<14;k++){T+=100;lv_indev_read(in);meeting_view_set(&m);}shot("m2.ppm");for(int k=0;k<8;k++){T+=100;lv_indev_read(in);meeting_view_set(&m);}ok=ok&&stops==1;
 m.recording=false;touch_put(&q,false,0,0,T);T+=60;lv_indev_read(in);T+=300;lv_indev_read(in);ok=ok&&starts==1&&stops==1;
 m.recording=true;m.dark=true;meeting_view_set(&m);finger(2500);shot("m3.ppm",700);ok=ok&&stops==1;
 m.recording=m.dark=false;m.saved=true;m.note=tr("It is on the microSD card. Start begins a new recording.");meeting_view_set(&m);shot("m5.ppm");m.saved=false;m.bad=true;m.note=tr("Ended because the battery is almost empty. The recording is saved.");meeting_view_set(&m);shot("m4.ppm");
 char mt[16];meeting_time(mt,16,59);ok=ok&&!strcmp(mt,"0:59");meeting_time(mt,16,7325);ok=ok&&!strcmp(mt,"2:02:05");
 printf("meeting: starts %d, stops %d %s\n",starts,stops,ok?"ok":"WRONG");bad|=!ok;
 return bad;}
