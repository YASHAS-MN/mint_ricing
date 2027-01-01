#define _POSIX_C_SOURCE 200809L
#include "metrics.h"
#include <stdio.h>
#include <stdint.h>
#include <inttypes.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>
#include <dirent.h>
#include <sys/statvfs.h>
#include <limits.h>
#include <unistd.h>
#include <ctype.h>
#include <errno.h>

typedef struct { uint64_t total, idle; bool valid; } Cpu;
typedef struct { uint64_t read, write; bool valid; } Disk;
static Cpu prev_cpu;
static Disk prev_disk;
static double prev_t;
static char cpu_path[PATH_MAX], gpu_path[PATH_MAX], disk_path[PATH_MAX];

static bool read_line(const char *p, char *out, size_t n) {
    FILE *f=fopen(p,"r");
    if (!f) return false;
    bool ok=fgets(out,(int)n,f)!=NULL;
    fclose(f);
    if (ok) out[strcspn(out,"\r\n")]=0;
    return ok;
}
static double number(const char *base,const char *leaf) {
    if (!base[0]) return NAN;
    char p[PATH_MAX], b[128], *end;
    int n=snprintf(p,sizeof p,"%s/%s",base,leaf);
    if(n<0 || (size_t)n>=sizeof p || !read_line(p,b,sizeof b)) return NAN;
    errno=0; double val=strtod(b,&end);
    return end==b || errno || !isfinite(val) ? NAN : val;
}
static void sensor(const char *name,char out[PATH_MAX]) {
    DIR *d=opendir("/sys/class/hwmon"); if (!d) return;
    struct dirent *e; char p[PATH_MAX], b[128];
    while ((e=readdir(d))) {
        if(strncmp(e->d_name,"hwmon",5)) continue;
        snprintf(p,sizeof p,"/sys/class/hwmon/%s/name",e->d_name);
        if(read_line(p,b,sizeof b) && !strcmp(b,name)) {
            snprintf(out,PATH_MAX,"/sys/class/hwmon/%s",e->d_name); break;
        }
    }
    closedir(d);
}
static double mono(void) {
    struct timespec t; if(clock_gettime(CLOCK_MONOTONIC,&t)) return 0;
    return t.tv_sec+t.tv_nsec/1e9;
}
static Cpu cpu_times(void) {
    char b[512]; Cpu c={0};
    uint64_t v[8]={0};
    if(!read_line("/proc/stat",b,sizeof b)) return c;
    int n=sscanf(b,"cpu %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64,
                 &v[0],&v[1],&v[2],&v[3],&v[4],&v[5],&v[6],&v[7]);
    if(n<4) return c;
    for(int i=0;i<n;i++) c.total+=v[i];
    c.idle=v[3]+v[4]; c.valid=true; return c;
}
static Disk disk_times(void) {
    FILE *f=fopen("/proc/diskstats","r"); Disk d={0}; if(!f) return d;
    char b[512], name[64];
    unsigned major,minor; uint64_t a[7];
    while(fgets(b,sizeof b,f)) {
        int n=sscanf(b,"%u %u %63s %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64,
            &major,&minor,name,&a[0],&a[1],&a[2],&a[3],&a[4],&a[5],&a[6]);
        if(n==10 && !strcmp(name,"nvme0n1")) { d.read=a[2]; d.write=a[6]; d.valid=true; break; }
    }
    fclose(f); return d;
}
static void numfmt(char *out,size_t n,double v,const char *fmt) {
    if(!isfinite(v)) snprintf(out,n,"N/A"); else snprintf(out,n,fmt,v);
}
static void temperature(char *out,size_t n,const char *path) {
    numfmt(out,n,number(path,"temp1_input")/1000.0,"%.0f°C");
}
#define NF(field,v,fmt) numfmt(s->field,sizeof s->field,(v),(fmt))
void metrics_init(void) {
    sensor("k10temp",cpu_path); sensor("amdgpu",gpu_path); sensor("nvme",disk_path);
    prev_cpu=cpu_times(); prev_disk=disk_times(); prev_t=mono();
}
void metrics_update(Stats *s) {
    Cpu c=cpu_times(); double cpu=NAN;
    if(c.valid && prev_cpu.valid && c.total>=prev_cpu.total && c.idle>=prev_cpu.idle) {
        uint64_t t=c.total-prev_cpu.total, idle=c.idle-prev_cpu.idle;
        cpu=t ? 100.0*(1.0-(double)idle/t) : 0.0;
        cpu=fmax(0,fmin(100,cpu));
    }
    prev_cpu=c; NF(cpu,cpu,"%.0f%%"); temperature(s->cpu_temp,sizeof s->cpu_temp,cpu_path);
    double mt=NAN, ma=NAN, st=NAN, sf=NAN; FILE *f=fopen("/proc/meminfo","r");
    if(f) {
        char line[256], key[64]; double v;
        while(fgets(line,sizeof line,f)) {
            if(sscanf(line,"%63[^:]: %lf",key,&v)!=2) continue;
            if(!strcmp(key,"MemTotal")) mt=v;
            else if(!strcmp(key,"MemAvailable")) ma=v;
            else if(!strcmp(key,"SwapTotal")) st=v;
            else if(!strcmp(key,"SwapFree")) sf=v;
        }
        fclose(f);
    }
    NF(ram,(mt-ma)/1048576.0,"%.1f GB"); NF(ram_pct,mt>0 ? (mt-ma)*100.0/mt : NAN,"%.0f%%");
    NF(swap,st>0 ? (st-sf)*100.0/st : st==0 ? 0.0 : NAN,"%.0f%%");
    NF(gpu,number(gpu_path,"device/gpu_busy_percent"),"%.0f%%");
    temperature(s->gpu_temp,sizeof s->gpu_temp,gpu_path);
    struct statvfs fs;
    if(!statvfs("/",&fs)) {
        double cap=(double)fs.f_frsize*fs.f_blocks, used=(double)fs.f_frsize*(fs.f_blocks-fs.f_bfree);
        snprintf(s->storage,sizeof s->storage,"%.0f/%.0f",used/1e9,cap/1e9);
    } else snprintf(s->storage,sizeof s->storage,"N/A");
    temperature(s->disk_temp,sizeof s->disk_temp,disk_path);
    double now=mono(); Disk d=disk_times(); double activity=NAN;
    if(d.valid && prev_disk.valid && now>prev_t) {
        uint64_t r=d.read>=prev_disk.read ? d.read-prev_disk.read : 0;
        uint64_t w=d.write>=prev_disk.write ? d.write-prev_disk.write : 0;
        activity=((double)r+w)*512.0/fmax(now-prev_t,0.001)/1048576.0;
    }
    prev_disk=d; prev_t=now; NF(disk_io,activity,"%.1f MB/s");
    const char *bat="/sys/class/power_supply/BAT0";
    NF(battery,number(bat,"capacity"),"%.0f%%");
    double power=number(bat,"power_now");
    if(!isfinite(power)) power=number(bat,"current_now")*number(bat,"voltage_now")/1e6;
    NF(power,fabs(power)/1e6,"%.1f W");
    char b[128]; double up;
    if(read_line("/proc/uptime",b,sizeof b) && sscanf(b,"%lf",&up)==1 && up>=0 && isfinite(up)) {
        uint64_t sec=(uint64_t)up;
        snprintf(s->uptime,sizeof s->uptime,"%"PRIu64"h %"PRIu64"m",sec/3600,sec%3600/60);
    } else snprintf(s->uptime,sizeof s->uptime,"N/A");
}
#ifdef METRICS_TEST
int main(void) {
    Stats s; metrics_init();
    struct timespec delay={2,0}; nanosleep(&delay,NULL);
    metrics_update(&s);
    printf("CPU %s | %s\nRAM %s (%s)\nGPU %s | %s\nStorage %s GB | %s\nDisk I/O %s\nBattery %s | %s\nSwap %s\nUptime %s\n",
        s.cpu,s.cpu_temp,s.ram,s.ram_pct,s.gpu,s.gpu_temp,s.storage,s.disk_temp,s.disk_io,s.battery,s.power,s.swap,s.uptime);
    return 0;
}
#endif
