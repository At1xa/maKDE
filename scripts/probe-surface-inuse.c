/*
 * probe-surface-inuse: whether IOSurfaceIsInUse sees a receiver process that
 * holds a status frame looked up from its mach port. make probe-surface-inuse
 * writes build/probe/surface-inuse.txt. 2026-11-28, Darwin 23.5: in use only
 * while the port is in flight; 0 while the receiver holds the surface.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <IOSurface/IOSurfaceRef.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <spawn.h>
#include <sys/wait.h>
#include "status-pixels.h"
extern char **environ;
static void say(double t, const char *s, IOSurfaceRef x){printf("%5.2fs %-30s inuse=%d\n",t,s,IOSurfaceIsInUse(x));fflush(stdout);}
int main(int argc,char **argv){
	char name[128]; snprintf(name,sizeof name,"org.mak4.probe.inuse.%d",argc>2?atoi(argv[2]):getpid());
	if(argc>1 && !strcmp(argv[1],"child")){
		mach_port_t port; pid_t o; uint64_t id; IOSurfaceRef s;
		if(mak4_status_pixels_listen(name,&port)!=KERN_SUCCESS)return 2;
		puts("child listening");fflush(stdout);
		if(mak4_status_receive_pixels(port,5000,&o,&id,&s,NULL)!=KERN_SUCCESS)return 3;
		puts("child holds surface");fflush(stdout);
		sleep(2); CFRelease(s); puts("child released surface");fflush(stdout);
		sleep(2); return 0;
	}
	char pid[16]; snprintf(pid,sizeof pid,"%d",getpid());
	char *cargv[]={argv[0],"child",pid,NULL}; pid_t child;
	posix_spawn(&child,argv[0],NULL,NULL,cargv,environ);
	mach_port_t host=MACH_PORT_NULL; int i;
	for(i=0;i<50 && bootstrap_look_up(bootstrap_port,name,&host)!=KERN_SUCCESS;i++)usleep(100000);
	IOSurfaceRef s=mak4_status_pixels_create(44,44);
	say(0,"created",s);
	if(mak4_status_send_pixels(host,1,s,MACH_PORT_NULL)!=KERN_SUCCESS){puts("send failed");return 1;}
	for(i=0;i<24;i++){say(i*0.25,"after send",s);usleep(250000);}
	waitpid(child,NULL,0); say(6,"child exited",s);
	return 0;
}
