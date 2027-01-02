/* early.c: a server closes each connection at once; where does a client wait?
 * early PORT COUNT MODE; MODE 0: connect() and recv() block; 1: poll() for up to 5 s before recv() */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
static volatile const char *stage = "start"; static volatile int n, accepted, fd;
static int port, lfd;
static struct sockaddr_in a;
static void *server(void *x){ for(;;){ int c=accept(lfd,0,0); if(c>=0){ accepted++; close(c);} } return 0; }
static void *watch(void *x){ int last=-1; for(;;){ sleep(5); if(n==last){
   int e=-1; socklen_t l=sizeof e; struct pollfd p={fd,POLLIN|POLLOUT,0}; struct sockaddr_in q; socklen_t ql=sizeof q; int g, r;
   r=poll(&p,1,0); g=getpeername(fd,(void*)&q,&ql); g=g?errno:0; getsockopt(fd,SOL_SOCKET,SO_ERROR,&e,&l);
   printf("HANG in %s, request %d, accepted %d, poll %d revents %x, SO_ERROR %s, getpeername %s\n", (char*)stage, n, accepted, r, p.revents, e?strerror(e):"0", g?strerror(g):"ok");
   fflush(stdout); { char cmd[99]; sprintf(cmd,"netstat | grep %d | grep -v time-wait",port); system(cmd);} _exit(1);} last=n; } }
int main(int c, char **v){ int count=atoi(v[2]), mode=atoi(v[3]), one=1, ce=0, se=0, re=0; pthread_t t; static char buf[200000];
   signal(SIGPIPE,SIG_IGN); port=atoi(v[1]); memset(buf,'y',sizeof buf);
   a.sin_family=AF_INET; a.sin_port=htons(port); a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
   lfd=socket(AF_INET,SOCK_STREAM,0); setsockopt(lfd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof one);
   if(bind(lfd,(void*)&a,sizeof a)||listen(lfd,50)){perror("listen");return 2;}
   pthread_create(&t,0,server,0); pthread_create(&t,0,watch,0);
   for(n=1;n<=count;n++){ char r[100]; int k; fd=socket(AF_INET,SOCK_STREAM,0);
      stage="connect"; if(connect(fd,(void*)&a,sizeof a)){ce++;close(fd);continue;}
      stage="send"; if(send(fd,buf,(n%40+1)*150,0)<0) se++;
      if(mode){ struct pollfd p={fd,POLLIN,0}; stage="poll"; if(poll(&p,1,5000)==0){printf("poll timed out at %d\n",n);close(fd);continue;} }
      stage="recv"; while((k=recv(fd,r,sizeof r,0))>0); if(k<0) re++;
      stage="close"; close(fd); }
   printf("%d requests done: %d connect, %d send, %d recv errors\n",count,ce,se,re); return 0; }
