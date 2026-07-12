// Keep panel children independent of the shell/terminal session that starts them.
// exec preserves the recorded PID, so normal panel off/preview teardown still owns it.
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
int main(int argc,char **argv){
    if(argc<2)return 2;
    if(signal(SIGHUP,SIG_IGN)==SIG_ERR){perror("panel session signal");return 1;}
    if(setsid()<0){fprintf(stderr,"panel session: %s\n",strerror(errno));return 1;}
    execvp(argv[1],argv+1);
    fprintf(stderr,"panel session exec: %s\n",strerror(errno));return 127;
}
