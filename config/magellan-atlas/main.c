#define _GNU_SOURCE
#include "atlas.h"
#include "layer-shell.h"
#include <wayland-client.h>
#include <wayland-cursor.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include <json-c/json.h>
#include <glib.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <time.h>

typedef struct {struct wl_buffer *buffer;cairo_surface_t *image;bool busy;} Frame;
static struct wl_display *display;
static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct zwlr_layer_shell_v1 *shell;
static struct zwlr_layer_surface_v1 *layer;
static struct wl_surface *surface,*cursor_surface;
static struct wl_seat *seat;
static struct wl_keyboard *keyboard;
static struct wl_pointer *pointer;
static struct wl_cursor_theme *cursor_theme;
static struct xkb_context *xkb;
static struct xkb_keymap *keymap;
static struct xkb_state *state;
static Frame frames[2];
static unsigned char *mapped;
static size_t mapped_size;
static int frame_w,frame_h;
static bool configured,dirty=true,closed,ready;
static double mx,my,scroll_delta;
static volatile sig_atomic_t interrupted;
static UI ui;
static uint32_t seat_name;
static int server=-1;

static void error(const char *s){fprintf(stderr,"magellan-atlas: %s\n",s);}
static void on_signal(int s){(void)s;interrupted=1;}

/* A per-user, per-Hyprland-session abstract UNIX socket. No stale PID file,
 * no broad pkill, no process remaining after the panel closes. */
static int toggle_socket(void){
    const char *session=getenv("HYPRLAND_INSTANCE_SIGNATURE");
    if(!session)session=getenv("WAYLAND_DISPLAY");
    if(!session)session="default";
    uint32_t hash=2166136261u;
    for(const unsigned char *p=(const unsigned char *)session;*p;p++)hash=(hash^*p)*16777619u;
    struct sockaddr_un addr={.sun_family=AF_UNIX};
    int n=snprintf(addr.sun_path+1,sizeof addr.sun_path-1,"magellan-atlas-%lu-%08x",(unsigned long)getuid(),hash);
    socklen_t len=(socklen_t)(offsetof(struct sockaddr_un,sun_path)+1+n);
    int fd=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
    if(fd<0)return -1;
    if(bind(fd,(struct sockaddr *)&addr,len)==0){
        if(listen(fd,4)==0){server=fd;return 1;}
        close(fd);return -1;
    }
    if(errno!=EADDRINUSE){close(fd);return -1;}
    close(fd);
    /* The first instance may still be between bind() and listen(). */
    for(int i=0;i<8;i++){
        fd=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0);
        if(fd<0)return -1;
        if(connect(fd,(struct sockaddr *)&addr,len)==0){close(fd);return 0;}
        int saved=errno;close(fd);
        if(saved!=ECONNREFUSED&&saved!=EINTR)return -1;
        struct timespec ts={.tv_nsec=20000000};nanosleep(&ts,NULL);
    }
    return -1;
}
static void socket_event(void){
    struct ucred peer;socklen_t len=sizeof peer;
    int fd=accept4(server,NULL,NULL,SOCK_CLOEXEC|SOCK_NONBLOCK);
    if(fd<0)return;
    if(getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&peer,&len)==0&&peer.uid==getuid())closed=true;
    close(fd);
}
static int int_field(json_object *o,const char *k,int fallback){
    json_object *v=NULL;return json_object_object_get_ex(o,k,&v)?json_object_get_int(v):fallback;
}
static void monitor_size(void){
    FILE *f=popen("hyprctl monitors -j","r");if(!f)return;
    GString *s=g_string_new("");char b[2048];size_t n;
    while((n=fread(b,1,sizeof b,f))&&s->len<1024*1024)g_string_append_len(s,b,n);
    int rc=pclose(f);
    json_object *a=rc==0?json_tokener_parse(s->str):NULL;g_string_free(s,TRUE);
    if(!a||!json_object_is_type(a,json_type_array)){if(a)json_object_put(a);return;}
    for(size_t i=0;i<json_object_array_length(a);i++){
        json_object *m=json_object_array_get_idx(a,i);
        json_object *v=NULL;
        if(!json_object_object_get_ex(m,"focused",&v)||!json_object_get_boolean(v))continue;
        double scale=json_object_object_get_ex(m,"scale",&v)?json_object_get_double(v):1;
        if(!isfinite(scale)||scale<.25)scale=1;
        int w=int_field(m,"width",1920),h=int_field(m,"height",1080);
        if(int_field(m,"transform",0)%2){int t=w;w=h;h=t;}
        w=(int)(w/scale);h=(int)(h/scale);
        if(w>650&&w-40<ui.width)ui.width=w-40;
        if(h>470&&h-56<ui.height)ui.height=h-56;
        break;
    }
    json_object_put(a);
}
static void clear_frames(void){
    for(int i=0;i<2;i++){
        if(frames[i].image)cairo_surface_destroy(frames[i].image);
        if(frames[i].buffer)wl_buffer_destroy(frames[i].buffer);
        frames[i]=(Frame){0};
    }
    if(mapped){munmap(mapped,mapped_size);mapped=NULL;mapped_size=0;}
    frame_w=frame_h=0;
}
static void release(void *data,struct wl_buffer *buf){(void)buf;((Frame *)data)->busy=false;}
static const struct wl_buffer_listener buffer_listener={.release=release};
static bool alloc_frames(void){
    clear_frames();
    int stride=cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32,ui.width);
    if(stride<0||ui.width>4096||ui.height>4096||ui.width<1||ui.height<1)return false;
    size_t bytes=(size_t)stride*ui.height;
    int fd=memfd_create("magellan-atlas",MFD_CLOEXEC);
    if(fd<0)return false;
    if(ftruncate(fd,(off_t)(2*bytes))){close(fd);return false;}
    void *data=mmap(NULL,2*bytes,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(data==MAP_FAILED){close(fd);return false;}
    mapped=data;mapped_size=2*bytes;
    struct wl_shm_pool *pool=wl_shm_create_pool(shm,fd,(int)mapped_size);
    for(int i=0;i<2;i++){
        Frame *f=&frames[i];
        f->buffer=wl_shm_pool_create_buffer(pool,(int)(i*bytes),ui.width,ui.height,stride,WL_SHM_FORMAT_ARGB8888);
        f->image=cairo_image_surface_create_for_data(mapped+i*bytes,CAIRO_FORMAT_ARGB32,ui.width,ui.height,stride);
        wl_buffer_add_listener(f->buffer,&buffer_listener,f);
    }
    wl_shm_pool_destroy(pool);close(fd);
    frame_w=ui.width;frame_h=ui.height;return true;
}
static void draw(void){
    if(!configured||!dirty||closed)return;
    if((frame_w!=ui.width||frame_h!=ui.height)&&!alloc_frames()){error("shared-memory allocation failed");closed=true;return;}
    for(int i=0;i<2;i++){
        Frame *f=&frames[i];if(f->busy)continue;
        cairo_t *cr=cairo_create(f->image);ui_render(cr,&ui);
        cairo_status_t status=cairo_status(cr);cairo_destroy(cr);
        if(status!=CAIRO_STATUS_SUCCESS){error(cairo_status_to_string(status));closed=true;return;}
        cairo_surface_flush(f->image);
        wl_surface_attach(surface,f->buffer,0,0);wl_surface_damage(surface,0,0,ui.width,ui.height);
        f->busy=true;wl_surface_commit(surface);dirty=false;ready=true;return;
    }
}
static void configure(void *d,struct zwlr_layer_surface_v1 *ls,uint32_t serial,uint32_t w,uint32_t h){
    (void)d;zwlr_layer_surface_v1_ack_configure(ls,serial);
    if(w&&w<=4096)ui.width=(int)w;
    if(h&&h<=4096)ui.height=(int)h;
    if(ui.width<590||ui.height<440){error("output is too small for the Atlas");closed=true;return;}
    configured=true;dirty=true;
}
static void layer_closed(void *d,struct zwlr_layer_surface_v1 *ls){(void)d;(void)ls;closed=true;}
static const struct zwlr_layer_surface_v1_listener layer_listener={.configure=configure,.closed=layer_closed};

static void keyboard_keymap(void *d,struct wl_keyboard *k,uint32_t format,int fd,uint32_t size){
    (void)d;(void)k;
    if(format!=WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1||!size){close(fd);return;}
    char *map=mmap(NULL,size,PROT_READ,MAP_PRIVATE,fd,0);close(fd);
    if(map==MAP_FAILED)return;
    struct xkb_keymap *newmap=xkb_keymap_new_from_string(xkb,map,XKB_KEYMAP_FORMAT_TEXT_V1,XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(map,size);if(!newmap)return;
    struct xkb_state *newstate=xkb_state_new(newmap);
    if(!newstate){xkb_keymap_unref(newmap);return;}
    if(state)xkb_state_unref(state);
    if(keymap)xkb_keymap_unref(keymap);
    keymap=newmap;state=newstate;
}
static void keyboard_enter(void *d,struct wl_keyboard *k,uint32_t serial,struct wl_surface *s,struct wl_array *keys){(void)d;(void)k;(void)serial;(void)s;(void)keys;}
static void keyboard_leave(void *d,struct wl_keyboard *k,uint32_t serial,struct wl_surface *s){(void)d;(void)k;(void)serial;(void)s;}
static bool mod(const char *name){return state&&xkb_state_mod_name_is_active(state,name,XKB_STATE_MODS_EFFECTIVE)>0;}
static void keyboard_key(void *d,struct wl_keyboard *k,uint32_t serial,uint32_t time,uint32_t key,uint32_t pressed){
    (void)d;(void)k;(void)serial;(void)time;
    if(pressed!=WL_KEYBOARD_KEY_STATE_PRESSED||!state)return;
    xkb_keysym_t sym=xkb_state_key_get_one_sym(state,key+8);
    bool ctrl=mod(XKB_MOD_NAME_CTRL),alt=mod(XKB_MOD_NAME_ALT),super=mod(XKB_MOD_NAME_LOGO),shift=mod(XKB_MOD_NAME_SHIFT);
    if(sym==XKB_KEY_Escape||(super&&sym==XKB_KEY_slash)){closed=true;return;}
    if(sym==XKB_KEY_Tab||sym==XKB_KEY_ISO_Left_Tab){ui_category(&ui,shift?-1:1);dirty=true;return;}
    if(sym==XKB_KEY_Up){ui_scroll(&ui,-1);dirty=true;return;}
    if(sym==XKB_KEY_Down){ui_scroll(&ui,1);dirty=true;return;}
    if(sym==XKB_KEY_Page_Up){ui_scroll(&ui,-ui.page);dirty=true;return;}
    if(sym==XKB_KEY_Page_Down){ui_scroll(&ui,ui.page);dirty=true;return;}
    if(sym==XKB_KEY_Home){ui.scroll=0;dirty=true;return;}
    if(sym==XKB_KEY_End){ui_scroll(&ui,1000000);dirty=true;return;}
    if(ctrl&&(sym==XKB_KEY_u||sym==XKB_KEY_U||sym==XKB_KEY_BackSpace)){ui_clear(&ui);dirty=true;return;}
    if(sym==XKB_KEY_BackSpace){ui_backspace(&ui);dirty=true;return;}
    if(ctrl||alt||super)return;
    char utf8[64];int n=xkb_state_key_get_utf8(state,key+8,utf8,sizeof utf8);
    if(n>0&&n<(int)sizeof utf8){ui_input(&ui,utf8);dirty=true;}
}
static void keyboard_modifiers(void *d,struct wl_keyboard *k,uint32_t serial,uint32_t depressed,uint32_t latched,uint32_t locked,uint32_t group){
    (void)d;(void)k;(void)serial;if(state)xkb_state_update_mask(state,depressed,latched,locked,0,0,group);
}
static void keyboard_repeat(void *d,struct wl_keyboard *k,int32_t rate,int32_t delay){(void)d;(void)k;(void)rate;(void)delay;}
static const struct wl_keyboard_listener keyboard_listener={.keymap=keyboard_keymap,.enter=keyboard_enter,.leave=keyboard_leave,.key=keyboard_key,.modifiers=keyboard_modifiers,.repeat_info=keyboard_repeat};
static void pointer_enter(void *d,struct wl_pointer *p,uint32_t serial,struct wl_surface *s,wl_fixed_t x,wl_fixed_t y){
    (void)d;(void)s;mx=wl_fixed_to_double(x);my=wl_fixed_to_double(y);
    if(!cursor_theme)cursor_theme=wl_cursor_theme_load(NULL,24,shm);
    if(!cursor_surface)cursor_surface=wl_compositor_create_surface(compositor);
    struct wl_cursor *cursor=cursor_theme?wl_cursor_theme_get_cursor(cursor_theme,"left_ptr"):NULL;
    if(cursor&&cursor->image_count){
        struct wl_cursor_image *im=cursor->images[0];
        struct wl_buffer *buf=wl_cursor_image_get_buffer(im);
        if(buf&&cursor_surface){wl_pointer_set_cursor(p,serial,cursor_surface,im->hotspot_x,im->hotspot_y);wl_surface_attach(cursor_surface,buf,0,0);wl_surface_damage(cursor_surface,0,0,im->width,im->height);wl_surface_commit(cursor_surface);}
    }
}
static void pointer_leave(void *d,struct wl_pointer *p,uint32_t serial,struct wl_surface *s){(void)d;(void)p;(void)serial;(void)s;}
static void pointer_motion(void *d,struct wl_pointer *p,uint32_t time,wl_fixed_t x,wl_fixed_t y){(void)d;(void)p;(void)time;mx=wl_fixed_to_double(x);my=wl_fixed_to_double(y);}
static void pointer_button(void *d,struct wl_pointer *p,uint32_t serial,uint32_t time,uint32_t button,uint32_t pressed){
    (void)d;(void)p;(void)serial;(void)time;
    if(button==BTN_LEFT&&pressed==WL_POINTER_BUTTON_STATE_PRESSED){ui_click(&ui,mx,my,&closed);dirty=true;}
}
static void pointer_axis(void *d,struct wl_pointer *p,uint32_t time,uint32_t axis,wl_fixed_t value){
    (void)d;(void)p;(void)time;if(axis!=WL_POINTER_AXIS_VERTICAL_SCROLL)return;
    scroll_delta+=wl_fixed_to_double(value);
    int steps=(int)(scroll_delta/10);
    if(steps){ui_scroll(&ui,steps);scroll_delta-=steps*10;dirty=true;}
}
static const struct wl_pointer_listener pointer_listener={.enter=pointer_enter,.leave=pointer_leave,.motion=pointer_motion,.button=pointer_button,.axis=pointer_axis};
static void seat_caps(void *d,struct wl_seat *s,uint32_t caps){
    (void)d;
    if((caps&WL_SEAT_CAPABILITY_KEYBOARD)&&!keyboard){keyboard=wl_seat_get_keyboard(s);wl_keyboard_add_listener(keyboard,&keyboard_listener,NULL);}
    else if(!(caps&WL_SEAT_CAPABILITY_KEYBOARD)&&keyboard){wl_keyboard_release(keyboard);keyboard=NULL;}
    if((caps&WL_SEAT_CAPABILITY_POINTER)&&!pointer){pointer=wl_seat_get_pointer(s);wl_pointer_add_listener(pointer,&pointer_listener,NULL);}
    else if(!(caps&WL_SEAT_CAPABILITY_POINTER)&&pointer){wl_pointer_release(pointer);pointer=NULL;}
}
static void seat_label(void *d,struct wl_seat *s,const char *name){(void)d;(void)s;(void)name;}
static const struct wl_seat_listener seat_listener={.capabilities=seat_caps,.name=seat_label};
static void global(void *d,struct wl_registry *r,uint32_t name,const char *iface,uint32_t version){
    (void)d;
    if(!strcmp(iface,"wl_compositor")&&!compositor)compositor=wl_registry_bind(r,name,&wl_compositor_interface,version<4?version:4);
    else if(!strcmp(iface,"wl_shm")&&!shm)shm=wl_registry_bind(r,name,&wl_shm_interface,1);
    else if(!strcmp(iface,"zwlr_layer_shell_v1")&&!shell)shell=wl_registry_bind(r,name,&zwlr_layer_shell_v1_interface,1);
    else if(!strcmp(iface,"wl_seat")&&!seat&&version>=3){seat=wl_registry_bind(r,name,&wl_seat_interface,version<4?version:4);seat_name=name;wl_seat_add_listener(seat,&seat_listener,NULL);}
}
static void global_removed(void *d,struct wl_registry *r,uint32_t name){(void)d;(void)r;if(name==seat_name)closed=true;}
static const struct wl_registry_listener registry_listener={.global=global,.global_remove=global_removed};
static int run_wayland(void){
    struct sigaction sa={.sa_handler=on_signal};sigemptyset(&sa.sa_mask);sigaction(SIGTERM,&sa,NULL);sigaction(SIGINT,&sa,NULL);
    xkb=xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if(!xkb){error("cannot initialize keyboard");return 1;}
    display=wl_display_connect(NULL);if(!display){error("cannot connect to Wayland");xkb_context_unref(xkb);return 1;}
    struct wl_registry *registry=wl_display_get_registry(display);wl_registry_add_listener(registry,&registry_listener,NULL);
    if(wl_display_roundtrip(display)<0||!compositor||!shm||!shell||!seat){error("required Wayland globals unavailable");goto done;}
    surface=wl_compositor_create_surface(compositor);
    /* Use protocol numeric constants for compatibility with MAGELLAN's minimal XML:
       overlay=3, exclusive keyboard=1. No anchors means centered. */
    layer=zwlr_layer_shell_v1_get_layer_surface(shell,surface,NULL,3,"magellan-atlas");
    zwlr_layer_surface_v1_add_listener(layer,&layer_listener,NULL);
    zwlr_layer_surface_v1_set_size(layer,ui.width,ui.height);
    zwlr_layer_surface_v1_set_anchor(layer,0);
    zwlr_layer_surface_v1_set_exclusive_zone(layer,0);
    zwlr_layer_surface_v1_set_keyboard_interactivity(layer,1);
    wl_surface_commit(surface);
    while(!closed&&!interrupted){
        if(wl_display_dispatch_pending(display)<0)break;
        draw();if(closed||interrupted)break;
        while(wl_display_prepare_read(display)!=0){
            if(wl_display_dispatch_pending(display)<0||closed||interrupted)goto done;
            draw();
        }
        short ev=POLLIN;
        if(wl_display_flush(display)<0){if(errno==EAGAIN)ev|=POLLOUT;else{wl_display_cancel_read(display);break;}}
        struct pollfd pfds[2]={{.fd=wl_display_get_fd(display),.events=ev},{.fd=server,.events=POLLIN}};
        int rc=poll(pfds,2,-1);
        if(rc<0){wl_display_cancel_read(display);if(errno==EINTR)continue;break;}
        if(pfds[0].revents&POLLIN){if(wl_display_read_events(display)<0)break;}else wl_display_cancel_read(display);
        if(pfds[1].revents&POLLIN)socket_event();
        if(pfds[0].revents&(POLLERR|POLLHUP|POLLNVAL))break;
    }
done:
    clear_frames();
    if(layer)zwlr_layer_surface_v1_destroy(layer);
    if(surface)wl_surface_destroy(surface);
    if(cursor_surface)wl_surface_destroy(cursor_surface);
    if(cursor_theme)wl_cursor_theme_destroy(cursor_theme);
    if(keyboard)wl_keyboard_release(keyboard);
    if(pointer)wl_pointer_release(pointer);
    if(state)xkb_state_unref(state);
    if(keymap)xkb_keymap_unref(keymap);
    xkb_context_unref(xkb);
    wl_registry_destroy(registry);wl_display_disconnect(display);
    return ready||closed||interrupted?0:1;
}
int main(int argc,char **argv){
    const char *file=NULL,*png=NULL,*query=NULL;bool dump=false;
    for(int i=1;i<argc;i++){
        if(!strcmp(argv[i],"--bindings")&&i+1<argc)file=argv[++i];
        else if(!strcmp(argv[i],"--render")&&i+1<argc)png=argv[++i];
        else if(!strcmp(argv[i],"--query")&&i+1<argc)query=argv[++i];
        else if(!strcmp(argv[i],"--dump"))dump=true;
        else{fprintf(stderr,"Usage: %s [--bindings fixture.json] [--render preview.png | --dump] [--query text]\n",argv[0]);return 2;}
    }
    if(!png&&!dump){
        int result=toggle_socket();if(result<=0){if(result<0)error("could not initialize toggle socket");return result==0?0:1;}
    }
    Model model;if(model_load(&model,file)<0){if(server>=0)close(server);return 1;}
    ui=(UI){.model=&model,.width=1100,.height=720,.category=-1};
    if(query)ui_input(&ui,query);
    int rc=0;
    if(dump){
        size_t *ids=g_new(size_t,model.group_count+1);size_t n=group_indices(&ui,ids);
        printf("%zu bindings, %zu actions (%zu matching)\n",model.count,model.group_count,n);
        for(size_t i=0;i<n;i++){Group *g=&model.groups[ids[i]];printf("%s\t%s\t%s\t%s\n",categories[g->category],g->label,g->keys,g->submap);}
        g_free(ids);
    }else if(png){
        cairo_surface_t *im=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,ui.width,ui.height);
        cairo_t *cr=cairo_create(im);ui_render(cr,&ui);
        cairo_status_t st=cairo_status(cr);cairo_destroy(cr);
        if(st==CAIRO_STATUS_SUCCESS)st=cairo_surface_write_to_png(im,png);
        cairo_surface_destroy(im);if(st!=CAIRO_STATUS_SUCCESS){error(cairo_status_to_string(st));rc=1;}
    }else{monitor_size();rc=run_wayland();}
    model_free(&model);if(server>=0)close(server);return rc;
}
