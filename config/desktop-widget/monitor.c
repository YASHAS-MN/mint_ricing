#define _GNU_SOURCE
#include <wayland-client.h>
#include "layer-shell.h"
#include "render.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <poll.h>
#include <math.h>
#include <sys/mman.h>
#include <time.h>
#include <fcntl.h>

static struct wl_display *display;
static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct zwlr_layer_shell_v1 *shell;
static struct wl_surface *surface;
static struct zwlr_layer_surface_v1 *layer;
static bool configured, dirty=true, closed, ready;
static volatile sig_atomic_t interrupted;
static cairo_surface_t *tux;
static Stats stats;
typedef struct { struct wl_buffer *buffer; cairo_surface_t *image; bool busy; } Frame;
static Frame frames[2];

static void die(const char *s) { fprintf(stderr,"magellan-monitor: %s\n",s); exit(1); }
static void on_signal(int signo) { (void)signo; interrupted=1; }
static double mono(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); return ts.tv_sec+ts.tv_nsec/1e9; }
static void global(void *data,struct wl_registry *reg,uint32_t name,const char *iface,uint32_t version) {
    (void)data;
    if(!strcmp(iface,"wl_compositor") && !compositor)
        compositor=wl_registry_bind(reg,name,&wl_compositor_interface,version<4?version:4);
    else if(!strcmp(iface,"wl_shm") && !shm)
        shm=wl_registry_bind(reg,name,&wl_shm_interface,1);
    else if(!strcmp(iface,"zwlr_layer_shell_v1") && !shell)
        shell=wl_registry_bind(reg,name,&zwlr_layer_shell_v1_interface,version<4?version:4);
}
static void removed(void *data,struct wl_registry *registry,uint32_t name) {
    (void)data; (void)registry; (void)name;
}
static const struct wl_registry_listener registry_listener={.global=global,.global_remove=removed};
static void on_configure(void *data,struct zwlr_layer_surface_v1 *ls,uint32_t serial,uint32_t w,uint32_t h) {
    (void)data; (void)w; (void)h;
    zwlr_layer_surface_v1_ack_configure(ls,serial); configured=true; dirty=true;
}
static void on_closed(void *data,struct zwlr_layer_surface_v1 *ls) { (void)data; (void)ls; closed=true; }
static const struct zwlr_layer_surface_v1_listener layer_listener={.configure=on_configure,.closed=on_closed};
static void release(void *data,struct wl_buffer *buffer) { (void)buffer; ((Frame *)data)->busy=false; }
static const struct wl_buffer_listener buffer_listener={.release=release};

static bool draw(void) {
    Frame *f=NULL;
    for(size_t i=0;i<2;i++) if(!frames[i].busy) { f=&frames[i]; break; }
    if(!f || !configured) return false;
    cairo_t *cr=cairo_create(f->image);
    render(cr,tux,&stats);
    cairo_status_t status=cairo_status(cr); cairo_destroy(cr);
    if(status!=CAIRO_STATUS_SUCCESS) die(cairo_status_to_string(status));
    cairo_surface_flush(f->image);
    wl_surface_attach(surface,f->buffer,0,0);
    wl_surface_damage(surface,0,0,WIDTH,HEIGHT);
    f->busy=true; wl_surface_commit(surface); dirty=false;
    if(!ready) {
        if(wl_display_flush(display)<0 && errno!=EAGAIN) die("failed to flush frame");
        ready=true; puts("READY"); fflush(stdout);
    }
    return true;
}
int main(int argc,char **argv) {
    tux=load_tux(); if(!tux) return 1;
    metrics_init(); metrics_update(&stats);
    if(argc==3 && !strcmp(argv[1],"--render")) {
        cairo_surface_t *im=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,WIDTH,HEIGHT);
        cairo_t *cr=cairo_create(im); render(cr,tux,&stats);
        cairo_status_t status=cairo_status(cr); cairo_destroy(cr);
        if(status==CAIRO_STATUS_SUCCESS) status=cairo_surface_write_to_png(im,argv[2]);
        cairo_surface_destroy(im); cairo_surface_destroy(tux);
        if(status!=CAIRO_STATUS_SUCCESS) die(cairo_status_to_string(status));
        return 0;
    }
    if(argc!=1) die("usage: magellan-monitor [--render output.png]");
    struct sigaction sa={.sa_handler=on_signal}; sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM,&sa,NULL); sigaction(SIGINT,&sa,NULL);
    display=wl_display_connect(NULL); if(!display) die("cannot connect to Wayland");
    struct wl_registry *registry=wl_display_get_registry(display);
    wl_registry_add_listener(registry,&registry_listener,NULL);
    if(wl_display_roundtrip(display)<0 || !compositor || !shm || !shell) die("Wayland compositor lacks required globals");
    int stride=cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32,WIDTH);
    if(stride<0) die("invalid image stride");
    size_t bytes=(size_t)stride*HEIGHT;
    int fd=memfd_create("magellan-monitor",MFD_CLOEXEC);
    if(fd<0 || ftruncate(fd,(off_t)(bytes*2))) die("cannot allocate shared memory");
    unsigned char *map=mmap(NULL,bytes*2,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(map==MAP_FAILED) die("cannot map shared memory");
    struct wl_shm_pool *pool=wl_shm_create_pool(shm,fd,(int)(bytes*2));
    for(int i=0;i<2;i++) {
        Frame *f=&frames[i];
        f->buffer=wl_shm_pool_create_buffer(pool,(int)(i*bytes),WIDTH,HEIGHT,stride,WL_SHM_FORMAT_ARGB8888);
        f->image=cairo_image_surface_create_for_data(map+i*bytes,CAIRO_FORMAT_ARGB32,WIDTH,HEIGHT,stride);
        if(cairo_surface_status(f->image)!=CAIRO_STATUS_SUCCESS) die("cannot create Cairo image surface");
        wl_buffer_add_listener(f->buffer,&buffer_listener,f);
    }
    wl_shm_pool_destroy(pool); close(fd);
    surface=wl_compositor_create_surface(compositor);
    // Exactly the existing GTK layer-shell namespace, layer, anchors and margins.
    layer=zwlr_layer_shell_v1_get_layer_surface(shell,surface,NULL,1,"magellan-monitor");
    zwlr_layer_surface_v1_add_listener(layer,&layer_listener,NULL);
    zwlr_layer_surface_v1_set_size(layer,WIDTH,HEIGHT);
    zwlr_layer_surface_v1_set_anchor(layer,8|1);
    zwlr_layer_surface_v1_set_margin(layer,200,20,0,0);
    zwlr_layer_surface_v1_set_exclusive_zone(layer,0);
    zwlr_layer_surface_v1_set_keyboard_interactivity(layer,0);
    struct wl_region *empty=wl_compositor_create_region(compositor);
    wl_surface_set_input_region(surface,empty); wl_region_destroy(empty);
    wl_surface_commit(surface);
    double next=mono()+2;
    while(!interrupted && !closed) {
        if(wl_display_dispatch_pending(display)<0) break;
        double now=mono();
        if(now>=next) { metrics_update(&stats); next=now+2; dirty=true; }
        if(dirty) draw();
        while(wl_display_prepare_read(display)!=0) {
            if(wl_display_dispatch_pending(display)<0) goto cleanup;
            if(closed || interrupted) goto cleanup;
            if(dirty) draw();
        }
        short events=POLLIN;
        if(wl_display_flush(display)<0) {
            if(errno==EAGAIN) events|=POLLOUT;
            else { wl_display_cancel_read(display); break; }
        }
        double wait=fmax(0,next-mono());
        struct pollfd p={.fd=wl_display_get_fd(display),.events=events};
        int r=poll(&p,1,(int)ceil(wait*1000));
        if(r<0) { wl_display_cancel_read(display); if(errno==EINTR) continue; break; }
        if(p.revents&POLLIN) { if(wl_display_read_events(display)<0) break; }
        else wl_display_cancel_read(display);
        if(p.revents&(POLLERR|POLLHUP|POLLNVAL)) break;
    }
cleanup:
    for(int i=0;i<2;i++) { cairo_surface_destroy(frames[i].image); wl_buffer_destroy(frames[i].buffer); }
    zwlr_layer_surface_v1_destroy(layer); wl_surface_destroy(surface);
    wl_registry_destroy(registry); wl_display_disconnect(display);
    munmap(map,bytes*2); cairo_surface_destroy(tux);
    return ready ? 0 : 1;
}
