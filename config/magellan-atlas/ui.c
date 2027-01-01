#include "atlas.h"
#include <pango/pangocairo.h>
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
typedef struct {double r,g,b,a;} Color;
static const Color white={.91,.90,.96,1}, muted={.66,.66,.76,1}, lavender={.80,.72,1,1}, ice={.64,.80,.99,1};
static void color(cairo_t *cr,Color c){cairo_set_source_rgba(cr,c.r,c.g,c.b,c.a);}
static void rounded(cairo_t *cr,double x,double y,double w,double h,double r){
    r=fmin(r,fmin(w,h)/2);cairo_new_sub_path(cr);
    cairo_arc(cr,x+w-r,y+r,r,-M_PI/2,0);cairo_arc(cr,x+w-r,y+h-r,r,0,M_PI/2);
    cairo_arc(cr,x+r,y+h-r,r,M_PI/2,M_PI);cairo_arc(cr,x+r,y+r,r,M_PI,3*M_PI/2);cairo_close_path(cr);
}
static void fill(cairo_t *cr,double x,double y,double w,double h,double r,Color c){
    rounded(cr,x,y,w,h,r);color(cr,c);cairo_fill(cr);
}
static void line(cairo_t *cr,double x,double y,double x2,double y2,Color c){
    color(cr,c);cairo_set_line_width(cr,1);cairo_move_to(cr,x,y);cairo_line_to(cr,x2,y2);cairo_stroke(cr);
}
static PangoLayout *layout(cairo_t *cr,const char *s,int size,bool bold,bool mono,int width,int lines){
    PangoLayout *l=pango_cairo_create_layout(cr);
    PangoFontDescription *font=pango_font_description_new();
    pango_font_description_set_family(font,mono?"monospace":"sans-serif");
    pango_font_description_set_absolute_size(font,size*PANGO_SCALE);
    pango_font_description_set_weight(font,bold?PANGO_WEIGHT_SEMIBOLD:PANGO_WEIGHT_NORMAL);
    pango_layout_set_font_description(l,font);pango_font_description_free(font);
    pango_layout_set_text(l,s,-1);
    if(width>0){pango_layout_set_width(l,width*PANGO_SCALE);pango_layout_set_wrap(l,PANGO_WRAP_WORD_CHAR);if(lines>0){pango_layout_set_height(l,-lines);pango_layout_set_ellipsize(l,PANGO_ELLIPSIZE_END);}}
    return l;
}
static int draw_text(cairo_t *cr,double x,double y,const char *s,int size,bool bold,bool mono,int width,int lines,Color c){
    PangoLayout *l=layout(cr,s,size,bold,mono,width,lines);
    int h=0;pango_layout_get_pixel_size(l,NULL,&h);color(cr,c);cairo_move_to(cr,x,y);pango_cairo_show_layout(cr,l);g_object_unref(l);return h;
}
static void right_text(cairo_t *cr,double x,double y,const char *s,int size,Color c){
    PangoLayout *l=layout(cr,s,size,false,true,0,0);
    int w=0;pango_layout_get_pixel_size(l,&w,NULL);color(cr,c);cairo_move_to(cr,x-w,y);pango_cairo_show_layout(cr,l);g_object_unref(l);
}
static void compass(cairo_t *cr,double x,double y){
    color(cr,lavender);cairo_set_line_width(cr,1.1);cairo_arc(cr,x,y,17,0,2*M_PI);cairo_stroke(cr);
    line(cr,x-20,y,x-15,y,muted);line(cr,x+15,y,x+20,y,muted);line(cr,x,y-20,x,y-15,muted);line(cr,x,y+15,x,y+20,muted);
    color(cr,lavender);cairo_move_to(cr,x+7,y-11);cairo_line_to(cr,x+2,y+2);cairo_line_to(cr,x-7,y+11);cairo_line_to(cr,x-2,y-2);cairo_close_path(cr);cairo_fill(cr);
    color(cr,ice);cairo_arc(cr,x,y,2.2,0,2*M_PI);cairo_fill(cr);
}
static int side_width(const UI *u){return u->width<840?168:208;}
static int top_y(void){return 152;}
static int bottom_y(const UI *u){return u->height-58;}
static int row_height(cairo_t *cr,const Group *g,int lw,int kw){
    PangoLayout *a=layout(cr,g->label,15,true,false,lw,0),*k=layout(cr,g->keys,13,false,true,kw,0);
    int ah=0,kh=0;pango_layout_get_pixel_size(a,NULL,&ah);pango_layout_get_pixel_size(k,NULL,&kh);
    g_object_unref(a);g_object_unref(k);
    int h=ah+28; if(kh+18>h)h=kh+18;
    return h<48?48:h;
}
void ui_render(cairo_t *cr,UI *u){
    int w=u->width,h=u->height,sw=side_width(u),lx=sw+34,r=w-28,tw=r-lx;
    cairo_set_operator(cr,CAIRO_OPERATOR_SOURCE);cairo_set_source_rgba(cr,0,0,0,0);cairo_paint(cr);cairo_set_operator(cr,CAIRO_OPERATOR_OVER);
    rounded(cr,7,7,w-14,h-14,19);
    cairo_pattern_t *bg=cairo_pattern_create_linear(0,0,w,h);
    cairo_pattern_add_color_stop_rgba(bg,0,.070,.069,.115,.84);
    cairo_pattern_add_color_stop_rgba(bg,.55,.053,.056,.083,.86);
    cairo_pattern_add_color_stop_rgba(bg,1,.044,.043,.069,.90);
    cairo_set_source(cr,bg);cairo_fill_preserve(cr);cairo_pattern_destroy(bg);
    cairo_pattern_t *edge=cairo_pattern_create_linear(0,0,w,h);
    cairo_pattern_add_color_stop_rgba(edge,0,.70,.57,1,.52);
    cairo_pattern_add_color_stop_rgba(edge,.50,.62,.70,.93,.12);
    cairo_pattern_add_color_stop_rgba(edge,1,.53,.40,.77,.25);
    cairo_set_source(cr,edge);cairo_set_line_width(cr,1);cairo_stroke(cr);cairo_pattern_destroy(edge);
    compass(cr,42,43);
    draw_text(cr,72,22,"SHORTCUT ATLAS",26,true,false,w-155,1,white);
    char count[100];snprintf(count,sizeof count,"M A G E L L A N   /   %zu active bindings",u->model->count);
    draw_text(cr,74,54,count,11,false,true,w-165,1,muted);
    fill(cr,w-58,26,32,32,8,(Color){.8,.8,1,.06});
    line(cr,w-48,36,w-36,48,muted);line(cr,w-36,36,w-48,48,muted);
    fill(cr,26,87,w-52,43,9,(Color){.73,.65,1,.085});
    rounded(cr,26.5,87.5,w-53,42,9);color(cr,(Color){.76,.68,1,.35});cairo_set_line_width(cr,1);cairo_stroke(cr);
    color(cr,lavender);cairo_set_line_width(cr,1.6);cairo_arc(cr,43,106,6,0,2*M_PI);cairo_stroke(cr);line(cr,47,111,52,116,lavender);
    draw_text(cr,64,97,*u->query?u->query:"Search actions, applications or keys...",16,false,false,w-146,1,*u->query?white:muted);
    if(*u->query)right_text(cr,w-42,100,"clear ×",12,lavender);
    else right_text(cr,w-42,100,"TYPE TO SEARCH",10,muted);
    line(cr,sw+16,149,sw+16,h-63,(Color){.73,.69,1,.13});
    int counts[CAT_COUNT]={0};int total=0;
    for(size_t i=0;i<u->model->group_count;i++)if(group_matches(u->model,&u->model->groups[i],u->query)){counts[u->model->groups[i].category]++;total++;}
    draw_text(cr,29,147,"CATEGORIES",10,true,true,sw-30,1,muted);
    int step=(h-240)/9;if(step>37)step=37;if(step<23)step=23;
    for(int i=-1;i<CAT_COUNT;i++){
        int y=174+(i+1)*step;
        bool sel=u->category==i;
        if(sel){fill(cr,24,y-3,sw-17,step-3,7,(Color){.65,.51,.98,.16});fill(cr,24,y+5,2,step-19<3?3:step-19,1,lavender);}
        draw_text(cr,35,y+3,i<0?"All shortcuts":categories[i],w<840?13:14,sel,false,sw-75,1,sel?lavender:white);
        char n[16];snprintf(n,sizeof n,"%d",i<0?total:counts[i]);right_text(cr,sw-3,y+4,n,11,sel?lavender:muted);
    }
    size_t *indices=g_new(size_t,u->model->group_count+1);
    size_t n=group_indices(u,indices);u->matches=n;
    if(u->scroll>=n)u->scroll=n?n-1:0;
    draw_text(cr,lx,top_y(),u->category<0?"All shortcuts":categories[u->category],16,true,false,tw-85,1,ice);
    char result[64];snprintf(result,sizeof result,"%zu actions",n);right_text(cr,r-13,top_y()+3,result,11,muted);
    line(cr,lx,178,r,178,(Color){.74,.69,1,.13});
    int yy=186, bottom=bottom_y(u),lw=(int)(tw*.51)-14,kw=tw-lw-40;
    u->visible=0;u->page=1;
    cairo_save(cr);cairo_rectangle(cr,lx-5,184,tw+5,bottom-184);cairo_clip(cr);
    for(size_t i=u->scroll;i<n;i++){
        Group *g=&u->model->groups[indices[i]];
        int rh=row_height(cr,g,lw,kw);
        if(yy+rh>bottom && u->visible>0)break;
        int actual=rh>bottom-yy?bottom-yy:rh;
        if(actual<35)break;
        draw_text(cr,lx,yy+3,g->label,15,true,false,lw,actual/18>2?actual/18-1:1,white);
        char *subtitle= *g->submap?g_strdup_printf("%s  ·  submap %s",categories[g->category],g->submap):g_strdup(categories[g->category]);
        draw_text(cr,lx,yy+actual-22,subtitle,11,false,false,lw,1,muted);g_free(subtitle);
        PangoLayout *keys=layout(cr,g->keys,13,false,true,kw-12,actual/17);
        int kh=0;pango_layout_get_pixel_size(keys,NULL,&kh);
        double bx=lx+lw+16,by=yy+(actual-kh-12)/2;
        fill(cr,bx,by,kw,kh+12,7,(Color){.50,.43,.80,.15});
        color(cr,lavender);cairo_move_to(cr,bx+6,by+6);pango_cairo_show_layout(cr,keys);g_object_unref(keys);
        line(cr,lx,yy+actual-1,r-13,yy+actual-1,(Color){.75,.75,.91,.07});
        yy+=actual;u->visible++;
        if(yy>=bottom)break;
    }
    cairo_restore(cr);
    if(!n){draw_text(cr,lx+2,214,"No matching shortcuts",20,true,false,tw-10,1,white);draw_text(cr,lx+2,247,"Try a different search or choose All shortcuts.",14,false,false,tw-10,2,muted);}
    if(n>u->visible && u->visible){
        double barh=bottom-188, thumb=fmax(18,barh*u->visible/n), offset=(barh-thumb)*(double)u->scroll/fmax(1,n-u->visible);
        fill(cr,r-4,188+fmin(barh-thumb,offset),3,thumb,1.5,(Color){.75,.65,1,.53});
    }
    u->page=u->visible>1?(int)u->visible-1:1;
    g_free(indices);
    line(cr,26,h-53,w-26,h-53,(Color){.73,.69,1,.13});
    draw_text(cr,29,h-40,"ESC Close    TAB Category    ↑ ↓ Scroll",11,false,true,w-175,1,muted);
    char page[96];if(n&&u->visible)snprintf(page,sizeof page,"%zu–%zu / %zu",u->scroll+1,u->scroll+u->visible,n);else snprintf(page,sizeof page,"0 / %zu",n);
    right_text(cr,w-29,h-40,page,11,muted);
}
void ui_scroll(UI *u,int delta){
    size_t n=group_indices(u,NULL);
    long next=(long)u->scroll+delta;
    if(next<0)next=0;
    /* Scroll to the last action, even if varied row heights change the page length. */
    if(n==0)next=0;else if((size_t)next>=n)next=(long)n-1;
    u->scroll=(size_t)next;
}
void ui_category(UI *u,int delta){
    int c=u->category+1; c=(c+delta+CAT_COUNT+1)%(CAT_COUNT+1);u->category=c-1;u->scroll=0;
}
void ui_click(UI *u,double x,double y,bool *close){
    if(x>=u->width-65&&y>=20&&y<=62){*close=true;return;}
    if(x>=u->width-118&&y>=87&&y<=130){ui_clear(u);return;}
    if(x>=20&&x<=side_width(u)+8&&y>=171){
        int step=(u->height-240)/9;if(step>37)step=37;if(step<23)step=23;
        int index=(int)(y-171)/step;
        if(index>=0&&index<=CAT_COUNT){u->category=index-1;u->scroll=0;}
    }
}
void ui_input(UI *u,const char *utf8){
    size_t a=strlen(u->query),b=strlen(utf8);
    if(a+b>=sizeof u->query||!g_utf8_validate(utf8,-1,NULL))return;
    for(const unsigned char *p=(const unsigned char *)utf8;*p;p++)if(*p<32||*p==127)return;
    memcpy(u->query+a,utf8,b+1);u->scroll=0;
}
void ui_backspace(UI *u){
    if(*u->query){char *p=g_utf8_find_prev_char(u->query,u->query+strlen(u->query));if(p)*p=0;}u->scroll=0;
}
void ui_clear(UI *u){u->query[0]=0;u->scroll=0;}
