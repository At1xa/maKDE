// Read-only Dock MIG tracer for our own probe processes: DYLD_INSERT_LIBRARIES
// into a binary that calls CoreDock getters; prints com.apple.dock.server
// request/reply bytes. Build: cc -dynamiclib dock-mig-tap.c -o dock-mig-tap.dylib
#include <mach/mach.h>
#include <stdio.h>
static void dump(const char *tag,const void *p,unsigned n){const unsigned char *b=p;fprintf(stderr,"%s",tag);for(unsigned i=0;i<n;i++)fprintf(stderr,"%s%02x",i%4?"":" ",b[i]);fprintf(stderr,"\n");}
mach_msg_return_t my_mach_msg(mach_msg_header_t *m,mach_msg_option_t o,mach_msg_size_t s,mach_msg_size_t r,mach_port_name_t p,mach_msg_timeout_t t,mach_port_name_t n){
 if((o&MACH_SEND_MSG) && m->msgh_id>=0x178f4 && m->msgh_id<0x17928)dump("REQ",m,s);
 int id=m->msgh_id;
 mach_msg_return_t k=mach_msg(m,o,s,r,p,t,n);
 if((o&MACH_RCV_MSG) && id>=0x178f4 && id<0x17928){fprintf(stderr,"kr=0x%x ",k);dump("REP",m,m->msgh_size);}
 return k;
}
__attribute__((used,section("__DATA,__interpose"))) static struct{void *a,*b;} i={(void*)my_mach_msg,(void*)mach_msg};
