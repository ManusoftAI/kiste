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
#include "meeting_list_view.h"
#include "meeting_page_view.h"
#include "history_view.h"
#include "swipe.h"
}
#include "touch_queue.h"
LV_IMG_DECLARE(wifi_1);LV_IMG_DECLARE(wifi_4);LV_IMG_DECLARE(logo);
using namespace esp_brookesia::apps;
static uint8_t fb[480*480*4]; static uint32_t T=1000;
static int bad;
static int level=60,saved;int cfg_level(int){return level;}bool cfg_level_set(int,int v){level=v;saved++;return true;}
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
 r=fresh();home_tile_t t={LV_SYMBOL_HOME,"Server",[](void*){},0,NULL,NULL};if(tiles_pages()){fprintf(stderr,"without tiles there is no page for them  WRONG\n");return 1;}tiles_add(&t);if(tiles_pages()!=1){fprintf(stderr,"the first tile has its page  WRONG\n");return 1;}t={LV_SYMBOL_HOME,"My app",[](void*){},0,[](char*o,size_t n){snprintf(o,n,"Office Mac\n%s",tr("reachable"));},[]()->const char*{return ui_place_symbol(2);}};tiles_add(&t);tiles_create(r);tiles_show(1);shot("d.ppm");
 r=fresh();auto*k=lv_obj_create(r);lv_obj_set_size(k,432,168);lv_obj_set_pos(k,24,66);lv_obj_add_event_cb(k,[](lv_event_t*){opened++;},LV_EVENT_CLICKED,0);
 lv_obj_update_layout(r); auto*in=lv_indev_create();lv_indev_set_type(in,LV_INDEV_TYPE_POINTER);lv_indev_set_read_cb(in,rd);lv_indev_add_event_cb(in,ic,LV_EVENT_ALL,0);
 for(int mode=0;mode<2;mode++){queued=mode;opened=0;q=touch_queue_t{};memset(kinds,0,sizeof kinds);
  for(int n=0;n<50;n++){ // 120 ms swipe of 250 px; LVGL reads once at the start and then draws for 200 ms
   uint32_t t0=T; auto step=[&](int ms){T=t0+ms;bool dn=ms<120;int x=350-ms*250/120;if(dn){live={(int16_t)x,150,true,ms==0,T};touch_put(&q,true,x,150,T);}else{live.down=false;touch_put(&q,false,0,0,T);}};
   step(0);lv_indev_read(in);for(int ms=10;ms<=120;ms+=10)step(ms);T=t0+200;lv_indev_read(in);T+=300;lv_indev_read(in);}
  if(mode&&(opened||kinds[TOUCH_LEFT]!=50))bad=1;printf("%s: 50 fast swipes -> app opened %d, left %d, taps %d\n",mode?"new":"old",opened,kinds[TOUCH_LEFT],kinds[TOUCH_TAP]);}
 opened=0;for(int n=0;n<50;n++){touch_put(&q,true,200,150,T);T+=80;touch_put(&q,false,0,0,T);T+=60;lv_indev_read(in);T+=300;}if(opened!=50)bad=1;printf("new: 50 taps -> opened %d\n",opened);
 // --- a row with a switch: a tap counts once, beside the switch and on it
 {static int turns;r=fresh();p=settings_ui::create_page(r);l=settings_ui::create_content_list(p);lv_obj_add_style(l,&a,0);settings_ui::add_section(l,tr("Output"),c);auto*s=settings_ui::add_switch_row(l,tr("Sound at the end"),false,b,e);lv_obj_add_event_cb(s,[](lv_event_t*){turns++;},LV_EVENT_VALUE_CHANGED,0);settings_ui::add_note(l,tr("Three notes say when an answer has been read out. With the display off they always do."),c);lv_obj_update_layout(r);
  lv_area_t at;lv_obj_get_coords(s,&at);int y=(at.y1+at.y2)/2;auto on=[&]{return lv_obj_has_state(s,LV_STATE_CHECKED);};auto press=[&](int x){touch_put(&q,true,x,y,T);T+=80;lv_indev_read(in);touch_put(&q,false,0,0,T);T+=60;lv_indev_read(in);T+=300;lv_indev_read(in);};
  bool good=!on();press(80);good=good&&on()&&turns==1;shot("s1.ppm",500);press((at.x1+at.x2)/2);good=good&&!on()&&turns==2;if(!good){bad=1;fprintf(stderr,"the row with a switch: %d turns, now %d  WRONG\n",turns,on());}}
 // --- volume, brightness: heard and seen with every movement, remembered once, also if the page goes away under the finger
 {static int applied,last;r=fresh();p=settings_ui::create_page(r);l=settings_ui::create_content_list(p);lv_obj_add_style(l,&a,0);auto*s=settings_ui::add_level(l,tr("Volume"),0,0,[](int v){applied++;last=v;},b);lv_obj_update_layout(r);
  lv_area_t at;lv_obj_get_coords(s,&at);int y=(at.y1+at.y2)/2;auto x=[&](int v){return at.x1+(at.x2-at.x1)*v/100;};auto drag=[&](int from,int to){for(int k=0;k<=10;k++){touch_put(&q,true,x(from+(to-from)*k/10),y,T);T+=30;lv_indev_read(in);}};auto lift=[&]{touch_put(&q,false,0,0,T);T+=60;lv_indev_read(in);T+=300;lv_indev_read(in);};
  bool good=!saved;drag(60,30);good=good&&applied>3&&!saved;lift();good=good&&saved==1&&level==last&&level>25&&level<35;shot("s2.ppm",500);
  drag(level,80);lv_obj_delete(p);good=good&&saved==2&&level==last&&level>75;lift();if(!good){bad=1;fprintf(stderr,"the slider: %d movements, %d times remembered, %d %d  WRONG\n",applied,saved,level,last);}}
 // --- meeting: a tap starts it, only holding the button for 2 s ends it
 static int starts,stops,lists; r=fresh();meeting_view_create(r,[]{starts++;},[]{stops++;},[]{lists++;});meeting_view_t m={};m.battery=82;m.note="";
 auto finger=[&](int ms,int y=264,int x=240){touch_put(&q,true,x,y,T);for(int k=0;k<ms;k+=100){T+=100;lv_indev_read(in);meeting_view_set(&m);}touch_put(&q,false,0,0,T);T+=60;lv_indev_read(in);T+=300;lv_indev_read(in);meeting_view_set(&m);};
 auto tap=[&](int y){touch_put(&q,true,240,y,T);T+=80;lv_indev_read(in);touch_put(&q,false,0,0,T);T+=60;lv_indev_read(in);T+=300;lv_indev_read(in);};
 meeting_view_set(&m);shot("m1.ppm");finger(100);bool ok=starts==1&&!stops;
 m.recording=true;m.seconds=3845;m.level=60;m.note=tr("To stop, hold the button\nor the right key for 2 seconds");finger(100);finger(1500);finger(100,440);ok=ok&&starts==1&&!stops&&!lists;
 touch_put(&q,true,240,264,T);for(int k=0;k<14;k++){T+=100;lv_indev_read(in);meeting_view_set(&m);}shot("m2.ppm");for(int k=0;k<8;k++){T+=100;lv_indev_read(in);meeting_view_set(&m);}ok=ok&&stops==1;
 m.recording=false;touch_put(&q,false,0,0,T);T+=60;lv_indev_read(in);T+=300;lv_indev_read(in);ok=ok&&starts==1&&stops==1;
 // the side key: not before 2 s, once for each press, and not when nothing is recorded
 {auto key=[&](int ms){for(int k=100;k<=ms;k+=100){T+=100;m.key_ms=k;meeting_view_set(&m);}m.key_ms=0;meeting_view_set(&m);};m.recording=true;key(1900);ok=ok&&stops==1;key(4000);ok=ok&&stops==2;m.recording=false;key(3000);ok=ok&&stops==2&&starts==1;stops=1;}
 m.recording=true;m.dark=true;meeting_view_set(&m);finger(2500);shot("m3.ppm",700);ok=ok&&stops==1;
 m.recording=m.dark=false;m.saved=true;m.note=tr("It is on the microSD card and goes to the server when there is Wi-Fi.");meeting_view_set(&m);shot("m5.ppm");m.saved=false;m.bad=true;m.note=tr("Ended because the battery is almost empty. The recording is saved.");meeting_view_set(&m);shot("m4.ppm");
finger(100,440);ok=ok&&lists==1&&starts==1;
 r=fresh();static int opened_row,talks;opened_row=-1;meeting_list_view_create(r,[](int i){opened_row=i;});meeting_list_view_set(nullptr,0,tr("No recordings yet"));shot("l1.ppm",500);
 {static meeting_row_t w[8]={};struct{const char*s,*sym;uint32_t c;}st[]={{tr("On the microSD card"),LV_SYMBOL_SD_CARD,UI_DIM},{tr("On its way to the server …"),LV_SYMBOL_UPLOAD,UI_DIM},{tr("Waits to be written down"),LV_SYMBOL_REFRESH,UI_DIM},{tr("Is being written down …"),LV_SYMBOL_EDIT,UI_DIM},{"",LV_SYMBOL_OK,UI_WARN},{tr("Could not be written down"),LV_SYMBOL_WARNING,UI_BAD},{tr("Nobody spoke"),LV_SYMBOL_MUTE,UI_DIM},{tr("Written down"),LV_SYMBOL_OK,UI_OK}};
 for(int k=0;k<8;k++){char day[24];snprintf(day,sizeof day,tr("%s, %d %s"),tr_day(k%7),24,tr_month((k+4)%12));char when[40];snprintf(when,sizeof when,"%s  %d:%02d",day,13,36+k);const char*ti=k==7?tr("Record a conversation"):k==4?"Budget 2027 / Dachrinne / Rinnenhalter":"";snprintf(w[k].title,sizeof w[k].title,"%s",ti[0]?ti:when);snprintf(w[k].length,sizeof w[k].length,"%s",k%2?"1:02:05":"4:26");if(ti[0])snprintf(w[k].state,sizeof w[k].state,"%s · %s",when,st[k].s);else snprintf(w[k].state,sizeof w[k].state,"%s",st[k].s);w[k].symbol=st[k].sym;w[k].color=st[k].c;}
 snprintf(w[4].state,sizeof w[4].state,tr("%s, sound for %d days"),tr("Speakers open"),2);
 meeting_list_view_set(w,8,tr("No connection to the server, the list may be old."));shot("l2.ppm");lv_obj_scroll_to_y(lv_obj_get_child(r,1),4000,LV_ANIM_OFF);shot("l3.ppm");meeting_list_view_set(w,7,"");shot("l4.ppm");lv_obj_scroll_to_y(lv_obj_get_child(r,1),0,LV_ANIM_OFF);lv_obj_update_layout(r);tap(66+88+40);ok=ok&&opened_row==1;}
 r=fresh();meeting_page_view_create(r,[]{talks++;});{meeting_page_t p={};p.title="Budget 2027, Dachrinne und Lieferzeit der Rinnenhalter";p.when="13:36  ·  1:02:05";p.state=tr("Speakers open");p.color=UI_WARN;p.talk=true;p.note=tr("Tap and talk: ask about it, have it summarised, filed or deleted, or say \"name the speakers\".");meeting_page_view_set(&p);shot("p1.ppm");tap(310);ok=ok&&talks==1;p.title=tr("Meeting");p.talk=false;p.state=tr("Is being written down …");p.color=UI_DIM;p.note=tr("Only with a connection to the server.");meeting_page_view_set(&p);shot("p2.ppm");tap(310);ok=ok&&talks==1;p.talk=true;p.state=tr("Nobody spoke");p.note=tr("There is nothing to read. Tap and say \"delete it\" if you do not need it.");meeting_page_view_set(&p);shot("p3.ppm");tap(310);ok=ok&&talks==2;}
 // --- what was before: conversations and dictations
 {static int row,taps;row=-1;static history_row_t w[6]={};const char*ti[]={"Dachrinne am Gartenhaus: Material und Lieferzeit","Vulkane","Rezept für Linsensuppe mit Kokosmilch und Ingwer für sechs Personen, dazu eine Einkaufsliste","Termine nächste Woche","ZOE","Reifen"};
 for(int k=0;k<6;k++){strcpy(w[k].text,ti[k]);char q1[24];snprintf(q1,sizeof q1,tr("  ·  %d questions"),k+2);char day[24];snprintf(day,sizeof day,tr("%s, %d %s"),tr_day(k),24,tr_month(11));snprintf(w[k].detail,sizeof w[k].detail,"%s  13:%d%s",day,10+k,q1);w[k].on=k==0;}
 r=fresh();history_list_create(r,tr("Conversations"),UI_ASK,[](int i){row=i;});history_list_set(w,6,"");shot("h1.ppm");tap(66+100+40);ok=ok&&row==1;
 r=fresh();history_list_create(r,tr("Dictations"),UI_DICTATION,[](int i){row=i;});for(auto&x:w){x.on=false;if(char*p=strstr(x.detail,"  \xC2\xB7"))*p=0;}history_list_set(w,2,"Deleted after 7 days");shot("h2.ppm");
 static hp_turn_t u[3];for(auto&x:u){strcpy(x.question,"Wie lang dauert die Lieferung der Rinnenhalter?");strcpy(x.answer,"Ungefähr zwei Wochen, steht in der Bestellung vom 12. Dezember. Bis dahin reicht das alte Stück mit der Klammer.");}
 for(auto look:{UI_ASK,UI_KIDS}){r=fresh();history_page_create(r,w[0].detail,look,tr("Go on with it"),[]{taps++;});strcpy(u[1].job,"j");strcpy(u[2].job,"j");history_page_turns(u,3,[](int i){row=10+i;});shot(look==UI_ASK?"h3.ppm":"h4.ppm");}finger(100,239,428);ok=ok&&row==12;tap(428);ok=ok&&taps==1;
 static int ins;r=fresh();history_page_create(r,w[1].detail,UI_DICTATION,tr("Delete"),[]{taps++;});history_page_second(tr("Insert"),[]{ins++;});history_page_note(tr("One moment …"));finger(100,428,350);finger(100,428,128);ok=ok&&taps==1&&!ins;history_page_text(u[0].answer);shot("h5.ppm");finger(100,428,350);history_page_button(tr("Delete?"),true);shot("h6.ppm");ok=ok&&taps==2&&!ins;history_page_button(tr("Delete"),false);finger(100,428,128);ok=ok&&taps==2&&ins==1;history_page_says(tr("No computer is waiting for it"));finger(100,428,350);finger(100,428,128);ok=ok&&taps==2&&ins==1;shot("h7.ppm");history_page_says(nullptr);finger(100,428,128);ok=ok&&ins==2;}
 char mt[16];meeting_time(mt,16,59);ok=ok&&!strcmp(mt,"0:59");meeting_time(mt,16,7325);ok=ok&&!strcmp(mt,"2:02:05");
 printf("meeting: starts %d, stops %d %s\n",starts,stops,ok?"ok":"WRONG");bad|=!ok;
 return bad;}
