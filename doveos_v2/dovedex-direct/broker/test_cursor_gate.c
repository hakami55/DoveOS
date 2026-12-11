#define _GNU_SOURCE
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/wait.h>
#include "cursor_gate.h"
int main(void){
 char path[]="/tmp/dex-cursor-test-XXXXXX";
 int seed=mkstemp(path);assert(seed>=0);close(seed);
 int input=dex_cursor_gate(path,0);assert(input>=0);
 /* Different open-file descriptions conflict, even in the same process. */
 int broker=dex_cursor_gate(path,1);assert(broker<0&&errno==EWOULDBLOCK);
 close(input);broker=dex_cursor_gate(path,1);assert(broker>=0);
 input=dex_cursor_gate(path,0);assert(input<0&&errno==EWOULDBLOCK);
 close(broker);
 /* Process death closes the input map/lock before the broker can proceed. */
 int pipefd[2];assert(!pipe(pipefd));pid_t child=fork();assert(child>=0);
 if(!child){
  close(pipefd[0]);int fd=dex_cursor_gate(path,0);assert(fd>=0);
  assert(write(pipefd[1],"R",1)==1);for(;;)pause();
 }
 close(pipefd[1]);char ready;assert(read(pipefd[0],&ready,1)==1);close(pipefd[0]);
 assert(dex_cursor_gate(path,1)<0);assert(!kill(child,SIGKILL));
 int status;assert(waitpid(child,&status,0)==child);
 broker=dex_cursor_gate(path,1);assert(broker>=0);close(broker);unlink(path);
 puts("PASS cursor gate: input blocks teardown; teardown blocks late input; process exit releases lock");
 return 0;
}
