#define _GNU_SOURCE
#include "src/power.h"
#include <assert.h>
#include <sys/stat.h>
#include <unistd.h>
static void make(const char *r, const char *n, const char *p, const char *v) {
    char path[4096]; snprintf(path, sizeof path, "%s/%s", r, n);
    mkdir(path, 0700);
    snprintf(path, sizeof path, "%s/%s/%s", r, n, p);
    FILE *f = fopen(path, "w"); assert(f);
    assert(fputs(v, f) >= 0); assert(!fclose(f));
}
int main(int argc, char **argv) {
    assert(argc == 2); const char *r = argv[1];
    PowerState old = {-1,-1}, s;
    assert(power_read_state(r).online == -1);
    make(r,"AC","type","Mains\n"); make(r,"AC","online","0\n");
    make(r,"BAT0","type","Battery\n"); make(r,"BAT0","capacity","95\n");
    make(r,"mouse","type","Battery\n"); make(r,"mouse","scope","Device\n"); make(r,"mouse","capacity","5\n");
    make(r,"usb-device","type","USB\n"); make(r,"usb-device","scope","Device\n"); make(r,"usb-device","online","1\n");
    s = power_read_state(r); assert(s.online == 0 && s.percent == 95);
    assert(!power_transition(&old,s)); // initial state
    make(r,"AC","online","1\n"); s = power_read_state(r); assert(power_transition(&old,s));
    assert(!power_transition(&old,s)); // duplicate event
    make(r,"BAT0","capacity","96\n"); s = power_read_state(r); assert(!power_transition(&old,s) && old.percent == 96);
    make(r,"USB_PD","type","USB_PD\n"); make(r,"USB_PD","online","1\n");
    make(r,"AC","online","0\n"); assert(!power_transition(&old,power_read_state(r))); // another adapter remains
    make(r,"USB_PD","online","0\n"); assert(power_transition(&old,power_read_state(r)) && old.online == 0);
    assert(!power_transition(&old,(PowerState){-1,-1}) && old.online == 0);
    make(r,"BAT0","capacity","invalid\n"); s = power_read_state(r); assert(s.percent == -1);
    puts("PASS: initial state, plug/unplug, duplicates, battery-only events, device scope, multiple adapters, unknown state.");
}
