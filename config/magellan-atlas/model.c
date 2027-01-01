#define _GNU_SOURCE
#include "atlas.h"
#include <json-c/json.h>
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <sys/wait.h>
const char *categories[CAT_COUNT]={"MAGELLAN","Applications","Windows","Workspaces","System","Screenshots","Media","Mouse"};
static const char *str(json_object *o,const char *key) {
    json_object *v=NULL;
    return json_object_object_get_ex(o,key,&v) && json_object_is_type(v,json_type_string)?json_object_get_string(v):"";
}
static int num(json_object *o,const char *key) {
    json_object *v=NULL;
    return json_object_object_get_ex(o,key,&v)?json_object_get_int(v):0;
}
static bool eq(const char *a,const char *b){return !strcasecmp(a,b);}
static bool has(const char *a,const char *b){return strcasestr(a,b)!=NULL;}
static const char *pretty_key(const char *k){
    static const struct {const char *a,*b;} pairs[]={
        {"Return","Enter"},{"KP_Enter","Num Enter"},{"Escape","Esc"},{"space","Space"},{"slash","/"},{"grave","`"},
        {"left","←"},{"right","→"},{"up","↑"},{"down","↓"},{"SUPER_L","Super"},{"SUPER_R","Super"},
        {"Control_L","Ctrl"},{"Control_R","Ctrl"},{"Alt_L","Alt"},{"Alt_R","Alt"},{"Shift_L","Shift"},{"Shift_R","Shift"},
        {"mouse_down","Scroll down"},{"mouse_up","Scroll up"},{"mouse:272","Left drag"},{"mouse:273","Right drag"},
        {"XF86AudioRaiseVolume","Volume +"},{"XF86AudioLowerVolume","Volume −"},{"XF86AudioMute","Mute"},
        {"XF86AudioMicMute","Mic mute"},{"XF86AudioNext","Next track"},{"XF86AudioPrev","Prev track"},
        {"XF86AudioPlay","Play"},{"XF86AudioPause","Pause"},{"XF86MonBrightnessUp","Brightness +"},{"XF86MonBrightnessDown","Brightness −"},
        {"Print","Print"},{"Delete","Del"}};
    for(size_t i=0;i<sizeof pairs/sizeof *pairs;i++) if(eq(k,pairs[i].a)) return pairs[i].b;
    return k;
}
static char *mod_prefix(int mask){
    GString *s=g_string_new("");
    const struct {int bit;const char *label;} mods[]={{64,"Super"},{4,"Ctrl"},{8,"Alt"},{1,"Shift"},{2,"Caps"},{16,"Mod2"},{32,"Mod3"},{128,"Mod5"}};
    for(size_t i=0;i<sizeof mods/sizeof *mods;i++) if(mask&mods[i].bit){
        if(s->len)g_string_append(s," + ");
        g_string_append(s,mods[i].label);
    }
    if(mask&~255){if(s->len)g_string_append(s," + ");g_string_append_printf(s,"Mod 0x%x",mask&~255);}
    return g_string_free(s,FALSE);
}
static char *full_key(const Binding *b) {
    char *p=mod_prefix(b->mask);
    /* Hyprland reports a release binding for Super itself with the same mask. */
    char *ret= (b->mask==64 && eq(b->display,"Super"))?g_strdup("Super"):
      *p?g_strdup_printf("%s + %s",p,b->display):g_strdup(b->display);
    g_free(p);return ret;
}
static bool one_digit(const char *arg){return strlen(arg)==1 && isdigit((unsigned char)*arg);}
static int numeric_workspace(const char *arg){return one_digit(arg)||eq(arg,"10");}
static const char *action(Binding *b) {
    const char *d=b->dispatcher,*a=b->arg,*k=b->key;
    b->category=4;
    if(eq(d,"exec")||eq(d,"execr")) {
        if(has(a,"magellan-atlas")){b->category=0;return "Shortcut Atlas";}
        if(has(a,"magellan-slices")){b->category=0;return "Wallpaper selector";}
        if(has(a,"magellan-dial")){b->category=0;return has(a," next")?"Cycle multifunction dial":"Multifunction dial";}
        if(has(a,"magellan-windows")){b->category=0;return has(a,"reverse")?"Window switcher · reverse":"Window switcher";}
        if(has(a,"magellan-drop")){b->category=0;return "Drop-down terminal";}
        if(has(a,"magellan-level")){b->category=0;return "Level widget";}
        if(has(a,"screenshot-")||has(a,"grim")||has(a,"slurp")){
            b->category=5;
            if(has(a,"screenshot-fullscreen"))return has(a,"--no-save-to-file")?"Full screen → clipboard":"Capture full screen";
            if(has(a,"screenshot-region"))return has(a,"--no-save-to-file")?"Region → clipboard":has(a,"--no-copy-to-clipboard")?"Region → file":"Capture region";
            return NULL;
        }
        if(has(a,"brightness")||has(k,"XF86MonBrightness")){b->category=6;return has(a,"brightness-up")||has(k,"BrightnessUp")?"Increase brightness":"Decrease brightness";}
        if(has(a,"wpctl set-volume")){b->category=6;return has(k,"RaiseVolume")?"Increase volume":has(k,"LowerVolume")?"Decrease volume":NULL;}
        if(has(a,"wpctl set-mute")){b->category=6;return has(a,"SOURCE")?"Mute microphone":"Mute speakers";}
        if(has(a,"playerctl")){b->category=6;return has(a,"play-pause")?"Play / pause":has(a,"previous")?"Previous track":has(a," next")?"Next track":NULL;}
        if(has(a,"noctalia msg")) {
            if(has(a,"launcher")){b->category=1;return "Application launcher";}
            if(has(a,"clipboard"))return "Clipboard history";
            if(has(a,"session lock"))return "Lock screen";
            if(has(a,"panel-toggle session"))return "Session menu";
            if(has(a,"settings-toggle"))return "Noctalia settings";
        }
        b->category=1;
        if(has(a,"btop"))return "System monitor";
        if(has(a,"cava-window"))return "Audio visualizer";
        if(eq(a,"gnome-terminal")||eq(a,"kitty")||eq(a,"foot")||eq(a,"alacritty"))return "Terminal";
        if(eq(a,"nemo")||eq(a,"thunar")||eq(a,"nautilus"))return "File manager";
        if(eq(a,"google-chrome")||eq(a,"google-chrome-stable"))return "Google Chrome";
        return NULL;
    }
    if(eq(d,"workspace")){
        b->category=3;
        if(numeric_workspace(a))return "Switch numbered workspace";
        if(eq(a,"99"))return "Switch to workspace 99";
        if(eq(a,"e-1")||eq(a,"e+1")||eq(a,"-1")||eq(a,"+1")) {
            if(has(k,"mouse_")){b->category=7;return "Previous / next workspace";}
            return "Previous / next workspace";
        }
        return NULL;
    }
    if(eq(d,"movetoworkspace")||eq(d,"movetoworkspacesilent")){
        b->category=3;
        if(numeric_workspace(a))return eq(d,"movetoworkspacesilent")?"Move silently to numbered workspace":"Move to numbered workspace";
        if(eq(a,"-1")||eq(a,"+1")||eq(a,"e-1")||eq(a,"e+1"))return "Move to adjacent workspace";
        return NULL;
    }
    if(has(d,"specialworkspace")){b->category=3;return NULL;}
    if(eq(d,"mouse")){b->category=7;return eq(a,"movewindow")?"Drag window":eq(a,"resizewindow")?"Resize by dragging":NULL;}
    b->category=2;
    if(eq(d,"killactive"))return "Close window";
    if(eq(d,"togglefloating"))return "Toggle floating";
    if(eq(d,"pseudo"))return "Pseudo tiling";
    if(eq(d,"togglesplit"))return "Toggle split orientation";
    if(eq(d,"movefocus")&&(eq(a,"l")||eq(a,"r")||eq(a,"u")||eq(a,"d")))return "Change window focus";
    if(eq(d,"movewindow")&&(eq(a,"l")||eq(a,"r")||eq(a,"u")||eq(a,"d")))return "Move window";
    if(eq(d,"resizeactive"))return "Resize window";
    if(eq(d,"fullscreen"))return eq(a,"1")?"Toggle maximize":eq(a,"0")||!*a?"Toggle fullscreen":NULL;
    if(eq(d,"fullscreenstate")&&eq(a,"0 0"))return "Restore window";
    if(eq(d,"exit")){b->category=4;return "Exit Hyprland";}
    if(eq(d,"submap")){b->category=4;return NULL;}
    if(eq(d,"pass")||eq(d,"sendshortcut")){b->category=4;return NULL;}
    return NULL;
}
static char *format_group_keys(const Model *m,const Group *g) {
    GString *out=g_string_new("");
    bool *used=g_new0(bool,g->count);
    for(size_t i=0;i<g->count;i++) {
        if(used[i])continue;
        const Binding *b=&m->bindings[g->members[i]];
        int mask=b->mask;
        /* Standalone Super release is not part of other Super chord aliases. */
        if(mask==64 && eq(b->display,"Super")){
            if(out->len)g_string_append(out,"   ·   ");
            g_string_append(out,"Super");used[i]=true;continue;
        }
        unsigned digits=0;
        size_t count=0;
        bool numbered=eq(g->label,"Switch numbered workspace")||eq(g->label,"Move to numbered workspace")||eq(g->label,"Move silently to numbered workspace");
        for(size_t j=i;j<g->count;j++){
            const Binding *c=&m->bindings[g->members[j]];
            if(used[j]||c->mask!=mask||(mask==64&&eq(c->display,"Super")))continue;
            count++;
            if(numbered&&one_digit(c->key)&&atoi(c->arg)==(*c->key=='0'?10:*c->key-'0'))digits|=1u<<(*c->key-'0');
        }
        if(out->len)g_string_append(out,"   ·   ");
        char *prefix=mod_prefix(mask);
        if(*prefix)g_string_append_printf(out,"%s + ",prefix);
        g_free(prefix);
        if(count==10&&digits==1023){
            g_string_append(out,"1–0");
            for(size_t j=i;j<g->count;j++)if(m->bindings[g->members[j]].mask==mask)used[j]=true;
        }else{
            bool first=true;
            for(size_t j=i;j<g->count;j++){
                const Binding *c=&m->bindings[g->members[j]];
                if(used[j]||c->mask!=mask||(mask==64&&eq(c->display,"Super")))continue;
                bool duplicate=false;
                for(size_t h=i;h<j;h++){
                    const Binding *prev=&m->bindings[g->members[h]];
                    if(prev->mask==mask&&eq(prev->display,c->display)){duplicate=true;break;}
                }
                if(!duplicate){if(!first)g_string_append(out," / ");g_string_append(out,c->display);first=false;}
                used[j]=true;
            }
        }
    }
    g_free(used);return g_string_free(out,FALSE);
}
static int cmp_group(const void *a,const void *b){
    const Group *x=a,*y=b;
    if(x->category!=y->category)return x->category-y->category;
    return strcasecmp(x->label,y->label);
}
static char *read_all(FILE *f){
    GString *s=g_string_new("");char buf[4096];size_t n;
    while((n=fread(buf,1,sizeof buf,f))){if(s->len+n>8*1024*1024){g_string_free(s,TRUE);return NULL;}g_string_append_len(s,buf,n);}
    if(ferror(f)){g_string_free(s,TRUE);return NULL;}
    return g_string_free(s,FALSE);
}
int model_load(Model *m,const char *file){
    memset(m,0,sizeof *m);
    FILE *f=file?fopen(file,"r"):popen("hyprctl binds -j","r");
    if(!f){perror(file?file:"hyprctl");return -1;}
    char *json=read_all(f);
    int status=file?fclose(f):pclose(f);
    if(!json||status){fprintf(stderr,"Could not read Hyprland bindings.\n");g_free(json);return -1;}
    enum json_tokener_error e;
    json_object *root=json_tokener_parse_verbose(json,&e);g_free(json);
    if(e!=json_tokener_success||!root||!json_object_is_type(root,json_type_array)){
        fprintf(stderr,"Binding data is not a JSON array.\n");if(root)json_object_put(root);return -1;
    }
    size_t n=json_object_array_length(root);
    m->bindings=g_new0(Binding,n);m->groups=g_new0(Group,n);
    for(size_t i=0;i<n;i++){
        json_object *o=json_object_array_get_idx(root,i);
        if(!json_object_is_type(o,json_type_object)||!*str(o,"dispatcher"))continue;
        size_t idx=m->count++;
        Binding *b=&m->bindings[idx];
        b->mask=num(o,"modmask");b->code=num(o,"keycode");
        b->key=g_strdup(str(o,"key"));b->dispatcher=g_strdup(str(o,"dispatcher"));b->arg=g_strdup(str(o,"arg"));b->submap=g_strdup(str(o,"submap"));
        b->display=*b->key?g_strdup(pretty_key(b->key)):g_strdup_printf("Code %d",b->code);
        const char *known=action(b),*desc=str(o,"description");
        b->label=*desc?g_strdup(desc):known?g_strdup(known):g_strdup_printf("%s%s%s",eq(b->dispatcher,"exec")?"Run":b->dispatcher,*b->arg?" ":"",b->arg);
        /* Keep distinct custom descriptions/actions separate unless the known mapping is intentionally grouped. */
        char *full=full_key(b);
        char *search=g_strjoin(" ",b->label,b->key,b->display,full,b->dispatcher,b->arg,b->submap,categories[b->category],NULL);
        b->search=g_utf8_casefold(search,-1);g_free(search);g_free(full);
        Group *g=NULL;
        for(size_t j=0;j<m->group_count;j++)if(m->groups[j].category==b->category&&eq(m->groups[j].label,b->label)&&eq(m->groups[j].submap,b->submap)){g=&m->groups[j];break;}
        if(!g){g=&m->groups[m->group_count++];g->category=b->category;g->label=g_strdup(b->label);g->submap=g_strdup(b->submap);}
        g->members=g_renew(size_t,g->members,g->count+1);
        g->members[g->count++]=idx;
    }
    json_object_put(root);
    for(size_t i=0;i<m->group_count;i++)m->groups[i].keys=format_group_keys(m,&m->groups[i]);
    qsort(m->groups,m->group_count,sizeof *m->groups,cmp_group);
    return 0;
}
void model_free(Model *m){
    for(size_t i=0;i<m->count;i++){Binding *b=&m->bindings[i];g_free(b->key);g_free(b->display);g_free(b->dispatcher);g_free(b->arg);g_free(b->submap);g_free(b->label);g_free(b->search);}
    for(size_t i=0;i<m->group_count;i++){Group *g=&m->groups[i];g_free(g->label);g_free(g->keys);g_free(g->submap);g_free(g->members);}
    g_free(m->bindings);g_free(m->groups);memset(m,0,sizeof *m);
}
bool group_matches(const Model *m,const Group *g,const char *query){
    if(!*query)return true;
    char *q=g_utf8_casefold(query,-1);
    char **terms=g_strsplit_set(q," \t+",-1);
    char *keys=g_utf8_casefold(g->keys,-1);
    bool result=true;
    for(size_t i=0;terms[i];i++){
        char *t=terms[i];if(!*t)continue;
        bool slash=!strcmp(t,"/");
        bool match=!slash&&strstr(keys,t)!=NULL;
        for(size_t j=0;!match&&j<g->count;j++){
            const Binding *b=&m->bindings[g->members[j]];
            match=slash?eq(b->display,"/"):strstr(b->search,t)!=NULL;
        }
        if(!match){result=false;break;}
    }
    g_free(keys);g_strfreev(terms);g_free(q);return result;
}
size_t group_indices(const UI *ui,size_t *out){
    size_t n=0;
    for(size_t i=0;i<ui->model->group_count;i++){
        Group *g=&ui->model->groups[i];
        if((ui->category<0||g->category==ui->category)&&group_matches(ui->model,g,ui->query)){
            if(out)out[n]=i;
            n++;
        }
    }
    return n;
}
