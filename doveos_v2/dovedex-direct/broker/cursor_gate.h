/* Both private input and broker must use this same inode. Never unlink the
 * lock file during a session. Shared lock covers every input framebuffer
 * access; exclusive lock covers hardware teardown and desktop handoff. */
#include <sys/file.h>
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>
static int dex_cursor_gate(const char *path,int exclusive){
 int fd=open(path,O_RDWR|O_CREAT|O_CLOEXEC,0600);
 if(fd<0)return -1;
 if(flock(fd,(exclusive?LOCK_EX:LOCK_SH)|LOCK_NB)){
  int error=errno;close(fd);errno=error;return -1;
 }
 return fd;
}
