#define _POSIX_C_SOURCE 200809L
#include "render.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <ctype.h>
#include <sys/utsname.h>
#include <limits.h>

typedef struct { double r,g,b; } Color;
static const Color blue={.55,.79,1}, purple={.77,.70,1}, amber={1,.73,.42},
    green={.53,.88,.73}, white={1,1,1}, soft={.8,.84,.9};
static const double PI=3.14159265358979323846;

cairo_surface_t *load_tux(void) {
    const char *override=getenv("MAGELLAN_TUX_PNG"), *home=getenv("HOME");
    char path[PATH_MAX];
    if(!override) {
        if(!home) return NULL;
        int n=snprintf(path,sizeof path,"%s/.conky/victorConky/LinuxLarge.png",home);
        if(n<0 || (size_t)n>=sizeof path) return NULL;
        override=path;
    }
    cairo_surface_t *image=cairo_image_surface_create_from_png(override);
    if(cairo_surface_status(image)!=CAIRO_STATUS_SUCCESS ||
        cairo_image_surface_get_width(image)<211 || cairo_image_surface_get_height(image)<303) {
        fprintf(stderr,"Cannot load original Tux PNG: %s\n",override);
        cairo_surface_destroy(image); return NULL;
    }
    return image;
}
static void text(cairo_t *cr,double x,double y,const char *value,double size,Color c,const char *font) {
    cairo_select_font_face(cr,font,CAIRO_FONT_SLANT_NORMAL,CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr,size);
    cairo_text_extents_t ext; cairo_text_extents(cr,value,&ext);
    cairo_move_to(cr,x-ext.width/2-ext.x_bearing,y);
    cairo_text_path(cr,value);
    // Current glass revision: no black stroke; text remains fully opaque.
    cairo_set_source_rgb(cr,c.r,c.g,c.b); cairo_fill(cr);
}
static void t(cairo_t *cr,double x,double y,const char *v,double size,Color c) {
    text(cr,x,y,v,size,c,"Zekton");
}
static void hexagon(cairo_t *cr,double x,double y,double radius,const char *label,const char *value,const char *sub,Color accent) {
    cairo_new_path(cr);
    for(int i=0;i<6;i++) {
        double a=(i*60-30)*PI/180.0, px=x+radius*cos(a), py=y+radius*sin(a);
        if(i==0) cairo_move_to(cr,px,py); else cairo_line_to(cr,px,py);
    }
    cairo_close_path(cr);
    cairo_set_source_rgba(cr,.035,.05,.085,.50); cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr,accent.r,accent.g,accent.b,.9); cairo_set_line_width(cr,1.3); cairo_stroke(cr);
    t(cr,x,y-21,label,12,accent); t(cr,x,y+4,value,24,white); t(cr,x,y+24,sub,11,soft);
}
static void cat(char *out,size_t n,const char *a,const char *b) { snprintf(out,n,"%s%s",a,b); }
void render(cairo_t *cr,cairo_surface_t *tux,const Stats *s) {
    cairo_set_operator(cr,CAIRO_OPERATOR_SOURCE); cairo_set_source_rgba(cr,0,0,0,0); cairo_paint(cr);
    cairo_set_operator(cr,CAIRO_OPERATOR_OVER);
    hexagon(cr,276,174,62,"","","",blue);
    cairo_save(cr); cairo_translate(cr,98,-94);
    const double outline[][2]={{167,233},{177,232},{188,234},{192,241},{192,254},{198,262},
        {206,278},{205,285},{211,292},{209,297},{195,303},{185,303},{180,299},
        {166,303},{158,303},{147,299},{147,286},{154,282},{158,272},{164,260},{168,253}};
    cairo_move_to(cr,outline[0][0],outline[0][1]);
    for(size_t i=1;i<sizeof outline/sizeof outline[0];i++) cairo_line_to(cr,outline[i][0],outline[i][1]);
    cairo_close_path(cr); cairo_clip(cr);
    cairo_set_source_surface(cr,tux,0,0); cairo_paint(cr); cairo_restore(cr);
    char user[128], clock[16]="--:--", date[64]="", buf[256];
    const char *login=getenv("USER"); if(!login) login="magellan";
    snprintf(user,sizeof user,"%s",login);
    for(char *p=user;*p;p++) *p=(char)toupper((unsigned char)*p);
    time_t now=time(NULL); struct tm tm;
    if(localtime_r(&now,&tm)) { strftime(clock,sizeof clock,"%H:%M",&tm); strftime(date,sizeof date,"%d %B %Y",&tm); }
    t(cr,169,25,user,14,blue); t(cr,169,76,clock,48,amber);
    text(cr,169,100,date,15,white,"Chinacat");
    hexagon(cr,169,174,62,"CPU",s->cpu,s->cpu_temp,blue);
    cat(buf,sizeof buf,s->ram_pct," used"); hexagon(cr,115,270,62,"RAM",s->ram,buf,purple);
    hexagon(cr,223,270,62,"AMD GPU",s->gpu,s->gpu_temp,green);
    hexagon(cr,169,366,62,"STORAGE","","",amber);
    t(cr,169,370,s->storage,20,white); t(cr,169,386,"GB",11,white); t(cr,169,404,s->disk_temp,12,white);
    hexagon(cr,115,462,62,"BATTERY",s->battery,s->power,green);
    hexagon(cr,223,462,62,"SWAP",s->swap,"Memory",purple);
    cat(buf,sizeof buf,"Disk I/O  ",s->disk_io); t(cr,169,554,buf,13,white);
    cat(buf,sizeof buf,"Uptime  ",s->uptime); t(cr,169,576,buf,13,white);
    struct utsname u;
    if(!uname(&u)) {
        t(cr,169,598,u.release,12,blue);
        cat(buf,sizeof buf,"LINUX  /  ",u.machine); t(cr,169,618,buf,11,white);
    }
}
#ifdef RENDER_TEST
int main(int argc,char **argv) {
    if(argc!=2) { fprintf(stderr,"usage: render-test output.png\n"); return 1; }
    Stats s; metrics_init(); metrics_update(&s);
    cairo_surface_t *tux=load_tux(); if(!tux) return 1;
    cairo_surface_t *surface=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,WIDTH,HEIGHT);
    cairo_t *cr=cairo_create(surface); render(cr,tux,&s);
    cairo_status_t status=cairo_status(cr);
    cairo_destroy(cr);
    if(status==CAIRO_STATUS_SUCCESS) status=cairo_surface_write_to_png(surface,argv[1]);
    cairo_surface_destroy(surface); cairo_surface_destroy(tux);
    return status!=CAIRO_STATUS_SUCCESS;
}
#endif
