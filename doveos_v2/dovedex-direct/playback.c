#include "live_packet.h"
#include <libavutil/opt.h>
/* DoveDeX Direct: wireless live MPEG-TS demux and guarded hardware presentation.
 * Derived from DovePlayer; the existing player/package is unchanged.
 * Video pixels stay in decoder-owned buffers. No software video decoder.
 * Pause/seek end the current epoch; the UI resumes in a fresh decoder session.
 */
#define _GNU_SOURCE
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <errno.h>
#include <math.h>
#include "video-ipc.h"
#include "audio-ipc.h"

static atomic_int stopping,failed,audio_ready,audio_finished,video_finished;
static volatile sig_atomic_t action;
static int video_fd=-1,control_fd=-1,audio_fd=-1;
static const char *filename;
static char state_path[256],state_next[256],stop_path[256];
static double target,limit_seconds,duration,origin,position;
static pthread_mutex_t clock_lock=PTHREAD_MUTEX_INITIALIZER;
static atomic_uint shown,dropped;
static unsigned packets,audio_blocks,audio_peak;static atomic_uint audio_skipped;static double audio_energy;static uint64_t audio_sample_count;
static double max_gap,last_present,max_late;
static int use_audio=0,video_index=-1,audio_index=-1;
static AVFormatContext *vf;static AVPacket *prefetched;
static AVBSFContext *bsf;
static AVCodecContext *ac;
static double media_zero,hard_deadline;
static int pes_direct;
static atomic_uint filler_skipped;
static pthread_mutex_t pipeline_lock=PTHREAD_MUTEX_INITIALIZER;
static struct {int64_t pts;double wall,demux_age;} pipeline[64];
static unsigned pipeline_next;
static double now(void);
static char edge_path[256];
/* Same reader as the accepted dex-legacy live player; the independent
 * receiver writes STAGE/video-edge.txt from the newest video PES PTS. */
static int live_edge(double *edge){
 if(!edge_path[0])return 0;
 FILE *f=fopen(edge_path,"r");if(!f)return 0;
 double pts,wall;int valid=fscanf(f,"%lf%lf",&pts,&wall)==2;fclose(f);
 if(!valid||!isfinite(pts)||!isfinite(wall))return 0;
 double age=now()-wall;if(age<0||age>.5)return 0;
 *edge=pts-media_zero+age;return isfinite(*edge);
}
static void note_submit(int64_t pts){
 double edge,age=-1;if(live_edge(&edge))age=(edge-pts/1e6)*1000;
 pthread_mutex_lock(&pipeline_lock);unsigned i=pipeline_next++%64;
 pipeline[i].pts=pts;pipeline[i].wall=now();pipeline[i].demux_age=age;pthread_mutex_unlock(&pipeline_lock);
}
static int measure_pipeline(int64_t pts,double *decode,double *demux){
 int found=0;pthread_mutex_lock(&pipeline_lock);
 for(unsigned n=0;n<64&&n<pipeline_next;n++){unsigned i=(pipeline_next-1-n)%64;
  if(pipeline[i].pts==pts){*decode=(now()-pipeline[i].wall)*1000;*demux=pipeline[i].demux_age;found=1;break;}}
 pthread_mutex_unlock(&pipeline_lock);return found;
}
static pthread_mutex_t aq_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t aq_changed=PTHREAD_COND_INITIALIZER;
static AVPacket *aq[128];static unsigned aq_read,aq_write;static int aq_eof;
static int queue_audio(AVPacket *p){
 if(p->pts!=AV_NOPTS_VALUE&&(p->pts+p->duration)*av_q2d(vf->streams[audio_index]->time_base)-media_zero<target-.001)return 0;
 pthread_mutex_lock(&aq_lock);
 if(aq_write-aq_read>=128){pthread_mutex_unlock(&aq_lock);return -1;}
 AVPacket *copy=av_packet_clone(p);if(!copy){pthread_mutex_unlock(&aq_lock);return -1;}
 aq[aq_write++%128]=copy;pthread_cond_signal(&aq_changed);pthread_mutex_unlock(&aq_lock);return 0;
}
static int pop_audio(AVPacket *p){
 pthread_mutex_lock(&aq_lock);
 while(aq_read==aq_write&&!aq_eof&&!atomic_load(&stopping)&&!action){
  struct timespec t;clock_gettime(CLOCK_REALTIME,&t);t.tv_nsec+=100000000;
  if(t.tv_nsec>=1000000000){t.tv_sec++;t.tv_nsec-=1000000000;}
  pthread_cond_timedwait(&aq_changed,&aq_lock,&t);
 }
 if(aq_read==aq_write){pthread_mutex_unlock(&aq_lock);return AVERROR_EOF;}
 AVPacket *next=aq[aq_read++%128];av_packet_move_ref(p,next);av_packet_free(&next);
 pthread_mutex_unlock(&aq_lock);return 0;
}
static void end_audio_queue(void){pthread_mutex_lock(&aq_lock);aq_eof=1;pthread_cond_broadcast(&aq_changed);pthread_mutex_unlock(&aq_lock);}


static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9;}
static int interrupted(void *unused){(void)unused;return atomic_load(&stopping)||action||(hard_deadline&&now()>hard_deadline);}
static void signal_action(int n){action=n==SIGUSR1?21:n==SIGUSR2?22:20;}
static void fail(const char *what){fprintf(stderr,"DOVEDEX_DIRECT_PLAYER_ERROR %s errno=%d\n",what,errno);atomic_store(&failed,1);atomic_store(&stopping,1);}
static int io(int fd,void *buf,size_t len,int send_it){
 while(len&&!atomic_load(&stopping)){
  ssize_t n=send_it?send(fd,buf,len,MSG_NOSIGNAL):recv(fd,buf,len,0);
  if(n<0&&errno==EINTR)continue;
  if(n<=0)return -1;
  buf=(char*)buf+n;len-=(size_t)n;
 }return len?-1:0;
}
static int connect_local(const char *name){
 int fd=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0);if(fd<0)return -1;
 struct sockaddr_un a={.sun_family=AF_UNIX};snprintf(a.sun_path,sizeof a.sun_path,"%s",name);
 struct timeval timeout={8,0};setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof timeout);setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof timeout);
 if(connect(fd,(struct sockaddr*)&a,sizeof a)){close(fd);return -1;}return fd;
}
static int receive_fd(int fd,rtk_msg *m,int *received){
 char c[CMSG_SPACE(4*sizeof(int))]={0};struct iovec v={m,sizeof *m};
 struct msghdr h={.msg_iov=&v,.msg_iovlen=1,.msg_control=c,.msg_controllen=sizeof c};
 ssize_t n;do n=recvmsg(fd,&h,MSG_CMSG_CLOEXEC);while(n<0&&errno==EINTR&&!action);
 if(n<=0)return -1;
 int first=-1,count=0,bad=h.msg_flags&MSG_CTRUNC;
 for(struct cmsghdr *p=CMSG_FIRSTHDR(&h);p;p=CMSG_NXTHDR(&h,p))if(p->cmsg_level==SOL_SOCKET&&p->cmsg_type==SCM_RIGHTS){
  if(p->cmsg_len<CMSG_LEN(0)){bad=1;continue;}
  int *fds=(int*)CMSG_DATA(p);for(size_t i=0;i<(p->cmsg_len-CMSG_LEN(0))/sizeof(int);i++)if(!count++)first=fds[i];else {close(fds[i]);bad=1;}
 }
 if(bad||count!=1){if(first>=0)close(first);return -1;}
 if((size_t)n<sizeof *m&&io(fd,(char*)m+n,sizeof *m-n,0)){close(first);return -1;}
 *received=first;return 0;
}
static int video_control(int op,uint32_t token){rtk_msg m={.magic=RTK_MAGIC,.type=op,.flags=token};return io(control_fd,&m,sizeof m,1);}
static int audio_command(int op,int arg,const void *data,unsigned bytes,int64_t *delay){
 da_message m={.magic=DA_MAGIC,.op=op,.size=bytes,.arg=arg};
 if(io(audio_fd,&m,sizeof m,1)||(bytes&&io(audio_fd,(void*)data,bytes,1))||io(audio_fd,&m,sizeof m,0)||m.magic!=DA_MAGIC||m.op!=(unsigned)op||m.arg<0)return -1;
 if(delay)*delay=m.delay;
 return 0;
}
static double clock_origin(void){pthread_mutex_lock(&clock_lock);double t=origin;pthread_mutex_unlock(&clock_lock);return t;}
static double get_position(void){pthread_mutex_lock(&clock_lock);double t=position;pthread_mutex_unlock(&clock_lock);return t;}
static void set_position(double t){pthread_mutex_lock(&clock_lock);position=t;pthread_mutex_unlock(&clock_lock);}
static void start_clock(void){
 pthread_mutex_lock(&clock_lock);
 if(!origin){double anchor=target,edge;
  if(live_edge(&edge)&&edge-.080>anchor&&edge-anchor<10)anchor=edge-.080;
  origin=now()+.030-anchor;
  printf("PLAYER_CLOCK target=%.6f live_anchor=%.6f wall=%.6f\n",target,anchor,origin);
 }
 pthread_mutex_unlock(&clock_lock);
}
static int wait_media(double pts,double ahead){
 while(!atomic_load(&stopping)&&!action){double o=clock_origin();if(o&&now()>=o+pts-ahead)return 0;usleep(1000);}return -1;
}
static void save_state(const char *state){
 FILE *f=fopen(state_next,"w");if(!f)return;
 fprintf(f,"%s\n%.6f\n%.6f\n%u\n%u\n",state,get_position(),duration,atomic_load(&shown),atomic_load(&dropped));fclose(f);rename(state_next,state_path);
}
static int open_file(AVFormatContext **ctx){
 *ctx=avformat_alloc_context();if(!*ctx)return -1;
 (*ctx)->interrupt_callback=(AVIOInterruptCB){interrupted,NULL};
 if(pes_direct)(*ctx)->flags|=AVFMT_FLAG_NOPARSE|AVFMT_FLAG_NOFILLIN;
 AVDictionary *options=NULL;av_dict_set(&options,"protocol_whitelist","udp",0);av_dict_set(&options,"probesize","1048576",0);av_dict_set(&options,"analyzeduration","5000000",0);if(pes_direct)av_dict_set(&options,"max_packet_size","3145728",0);
 int rc=avformat_open_input(ctx,filename,NULL,&options);av_dict_free(&options);
 if(rc>=0&&pes_direct){
  int64_t limit=0;
  if(av_opt_get_int((*ctx)->priv_data,"max_packet_size",0,&limit)<0||limit!=3145728){fail("bounded PES assembly library unavailable");return -1;}
  printf("PLAYER_PES_ASSEMBLY max_bytes=%lld original_timestamps=1\n",(long long)limit);
 }

 return rc<0||avformat_find_stream_info(*ctx,NULL)<0?-1:0;
}
static void *send_video(void *unused){
 (void)unused;AVPacket *p=av_packet_alloc(),*out=av_packet_alloc();int done=0;int64_t last_pts=AV_NOPTS_VALUE;
 if(!p||!out){fail("packet allocation");goto end;}
 while(!atomic_load(&stopping)&&!action){
  int rc=0;if(prefetched){av_packet_move_ref(p,prefetched);av_packet_free(&prefetched);}else rc=av_read_frame(vf,p);if(rc<0){if(rc!=AVERROR_EOF&&!action)fail("video read");break;}
  if(p->stream_index==audio_index){
   if(queue_audio(p)){av_packet_unref(p);fail("bounded live audio queue overflow");break;}
   av_packet_unref(p);continue;
  }
  if(p->stream_index!=video_index){av_packet_unref(p);continue;}
  if(pes_direct&&dex_h264_filler_packet(p->data,p->size)){filler_skipped++;av_packet_unref(p);continue;}
  if(av_bsf_send_packet(bsf,p)<0){fail("H264 packet conversion");break;}
  while(av_bsf_receive_packet(bsf,out)==0){
   int64_t pts=out->pts==AV_NOPTS_VALUE?out->dts:out->pts;
   if(pts==AV_NOPTS_VALUE||out->size<=0||(unsigned)out->size>RTK_LIMIT){av_packet_unref(out);fail("unsupported video timestamps or packet size");goto end;}
   double seconds=pts*av_q2d(bsf->time_base_out)-media_zero;
   if(limit_seconds>0&&seconds>target+limit_seconds+1){done=1;av_packet_unref(out);break;}
   rtk_msg m={.magic=RTK_MAGIC,.type=RTK_PACKET,.size=out->size,.pts=(int64_t)llround(seconds*1e6)};
   if(pes_direct&&last_pts!=AV_NOPTS_VALUE&&m.pts<=last_pts){av_packet_unref(out);fail("PES video is not frame-aligned; retry parser mode");goto end;}last_pts=m.pts;
   note_submit(m.pts);
   if(io(video_fd,&m,sizeof m,1)||io(video_fd,out->data,out->size,1)){av_packet_unref(out);if(!atomic_load(&stopping)&&!action)fail("video input channel");goto end;}
   packets++;av_packet_unref(out);
  }if(done)break;
 }
 if(!atomic_load(&stopping)&&!action){rtk_msg m={.magic=RTK_MAGIC,.type=RTK_DRAIN};if(io(video_fd,&m,sizeof m,1))fail("video drain");}
end:end_audio_queue();av_packet_free(&p);av_packet_free(&out);return NULL;
}
static int output_audio_frame(AVFrame *f,SwrContext **resampler,double *next_pts){
 if(!*resampler){
  int64_t layout=f->channel_layout?(int64_t)f->channel_layout:av_get_default_channel_layout(f->channels);
  *resampler=swr_alloc_set_opts(NULL,AV_CH_LAYOUT_STEREO,AV_SAMPLE_FMT_S16,48000,layout,f->format,f->sample_rate,0,NULL);
  if(!*resampler||swr_init(*resampler)<0)return -1;
 }
 double pts=f->best_effort_timestamp==AV_NOPTS_VALUE?*next_pts:f->best_effort_timestamp*av_q2d(vf->streams[audio_index]->time_base)-media_zero;
 int capacity=(int)av_rescale_rnd(swr_get_delay(*resampler,f->sample_rate)+f->nb_samples,48000,f->sample_rate,AV_ROUND_UP);
 if(capacity<=0||capacity>32768)return -1;
 uint8_t *pcm=av_malloc((size_t)capacity*4);if(!pcm)return -1;
 int count=swr_convert(*resampler,&pcm,capacity,(const uint8_t**)f->extended_data,f->nb_samples);
 if(count<0){av_free(pcm);return -1;}
 *next_pts=pts+(double)count/48000;
 const int16_t *samples=(const int16_t*)pcm;
 for(int i=0;i<count*2;i++){int v=samples[i],a=v<0?-v:v;if((unsigned)a>audio_peak)audio_peak=(unsigned)a;audio_energy+=(double)v*v;audio_sample_count++;}

 int skip=pts<target?(int)ceil((target-pts)*48000):0;if(skip>count)skip=count;
 for(int at=skip;at<count;){
  double t=pts+(double)at/48000;if(limit_seconds>0&&t>=target+limit_seconds)break;
  int n=count-at;if(n>960)n=960;
  double base=clock_origin();
  if(base&&t+(double)n/48000<now()-base-.020){at+=n;audio_skipped+=(unsigned)n;continue;}

  if(wait_media(t,.065)){av_free(pcm);return 0;}
  if(audio_command(DA_PLAY,0,pcm+at*4,n*4,NULL)){av_free(pcm);return -1;}
  at+=n;audio_blocks++;
  if(video_index<0)set_position(t);
  if(audio_blocks%100==0){int64_t delay=0;if(audio_command(DA_DELAY,0,NULL,0,&delay)){av_free(pcm);return -1;}
   printf("PLAYER_AUDIO pts=%.6f clock=%.6f reported_delay_ms=%.3f peak=%u rms=%.3f\n",t,now()-clock_origin(),delay/1000.0,audio_peak,audio_sample_count?sqrt(audio_energy/audio_sample_count):0);}
 }
 av_free(pcm);return 0;
}
static void *audio_loop(void *unused){
 (void)unused;AVPacket *p=av_packet_alloc();AVFrame *f=av_frame_alloc();SwrContext *resampler=NULL;double next_pts=target;
 if(!p||!f||audio_command(DA_OPEN,48000,NULL,0,NULL)){fail("audio output open");goto end;}
 atomic_store(&audio_ready,1);if(video_index<0)start_clock();
 int eof=0;
 while(!atomic_load(&stopping)&&!action){
  if(!eof){int rc=pop_audio(p);if(rc<0){if(rc!=AVERROR_EOF&&!action){fail("audio read");break;}eof=1;}
   else if(p->stream_index!=audio_index){av_packet_unref(p);continue;}}
  int rc=avcodec_send_packet(ac,eof?NULL:p);av_packet_unref(p);
  if(rc<0&&rc!=AVERROR_EOF){fail("audio packet decode");break;}
  while((rc=avcodec_receive_frame(ac,f))==0){
   if(output_audio_frame(f,&resampler,&next_pts)){if(!action&&!atomic_load(&stopping))fail("audio playback");break;}
   av_frame_unref(f);if(atomic_load(&stopping)||action)break;
  }
  if(eof||(limit_seconds>0&&next_pts>=target+limit_seconds))break;
 }
 if(!atomic_load(&stopping)&&!action){
  /* This legacy ALSA driver leaves nonblocking drain at EAGAIN. Finish the
   * scheduled samples plus one device buffer before closing, without looping
   * an unsupported drain operation or truncating the final sound. */
  double end=limit_seconds>0?fmin(next_pts,target+limit_seconds):next_pts;
  if(!wait_media(end+.12,0)&&audio_command(DA_STOP,0,NULL,0,NULL))fail("audio stop");
 }
end:swr_free(&resampler);av_frame_free(&f);av_packet_free(&p);atomic_store(&audio_finished,1);return NULL;
}
static void *receive_video(void *unused){
 (void)unused;double report=now();
 while(!atomic_load(&stopping)&&!action){
  rtk_msg m;rtk_shared_info info;int shared=-1;
  if(receive_fd(video_fd,&m,&shared)){if(!atomic_load(&stopping)&&!action)fail("video output channel");break;}
  close(shared); // Metadata only; client never maps or alters decoder pixels.
  if(m.magic==RTK_MAGIC&&m.type==RTK_DRAIN)break;
  if(m.magic!=RTK_MAGIC||m.type!=RTK_SHARED_FRAME||m.size>RTK_LIMIT||io(video_fd,&info,sizeof info,0)){fail("video metadata");break;}
  double pts=m.pts/1e6,ready_wall=now(),decode_delay=0,demux_age=0;int timed=measure_pipeline(m.pts,&decode_delay,&demux_age);
  if(pts+0.0005<target){if(video_control(RTK_RELEASE,m.flags))fail("preroll release");continue;}
  if(limit_seconds>0&&pts>=target+limit_seconds){video_control(RTK_RELEASE,m.flags);break;}
  while(!atomic_load(&audio_ready)&&!atomic_load(&stopping)&&!action)usleep(1000);
  start_clock();if(wait_media(pts,0))break;
  double t=now(),late=t-clock_origin()-pts;if(late>max_late)max_late=late;
  if(late>.100){dropped++;}
  else{
   if(video_control(RTK_DISPLAY,m.flags)){fail("presentation channel");break;}
   if(shown&&t-last_present>max_gap)max_gap=t-last_present;
   last_present=t;shown++;set_position(pts);
  }
  if(video_control(RTK_RELEASE,m.flags)){fail("buffer release channel");break;}
  if(t-report>=1){
   printf("PLAYER_VIDEO position=%.3f shown=%u dropped=%u late_ms=%.3f\n",get_position(),atomic_load(&shown),atomic_load(&dropped),late*1000);
   double edge;if(live_edge(&edge))printf("PLAYER_LIVE_BUFFER delay_ms=%.3f audio_skipped=%u\n",(edge-pts)*1000,atomic_load(&audio_skipped));
   if(timed)printf("PLAYER_PIPELINE demux_age_ms=%.3f decode_ipc_ms=%.3f schedule_ms=%.3f filler_skipped=%u\n",demux_age,decode_delay,(t-ready_wall)*1000,atomic_load(&filler_skipped));
   report=t;
  }
 }
 atomic_store(&video_finished,1);return NULL;
}
int main(int argc,char **argv){
 setvbuf(stdout,NULL,_IOLBF,0);sigset_t clear;sigemptyset(&clear);sigprocmask(SIG_SETMASK,&clear,NULL);signal(SIGPIPE,SIG_IGN);
 struct sigaction sa={.sa_handler=signal_action};sigemptyset(&sa.sa_mask);
 sigaction(SIGINT,&sa,NULL);sigaction(SIGTERM,&sa,NULL);sigaction(SIGUSR1,&sa,NULL);sigaction(SIGUSR2,&sa,NULL);
 /* argv: SECONDS (0 = until the session ends; 1-60 bounded trial), STAGE, optional "audio". */
 if(argc==4&&!strcmp(argv[3],"audio"))use_audio=1;else if(argc!=3)return 2;
 if(strncmp(argv[2],"/tmp/dovedex-direct-trial-",26)||strlen(argv[2])>160||strchr(argv[2]+26,'/'))return 2;
 for(const char *c=argv[2]+26;*c;c++)if(!((*c>='a'&&*c<='z')||(*c>='A'&&*c<='Z')||(*c>='0'&&*c<='9')||*c=='-'))return 2;
 snprintf(state_path,sizeof state_path,"%s/player.state",argv[2]);
 snprintf(state_next,sizeof state_next,"%s/player.state.next",argv[2]);
 snprintf(stop_path,sizeof stop_path,"%s/stop",argv[2]);
 snprintf(edge_path,sizeof edge_path,"%s/video-edge.txt",argv[2]);
 avformat_network_init();hard_deadline=now()+90;
 pes_direct=0;
 printf("PLAYER_DEMUX mode=%s\n",pes_direct?"PES-direct":"parser");
 /* About 8 MiB, bounded: the network keeps arriving while the desktop releases
  * VOUT and OMX starts. The previous ~3 MiB FIFO overflowed during that delay.
  * Keep overflow fatal so a sustained stall is visible, not silently dropped.
  * This startup cushion is not a low-latency qualification. */
 char *resolved=strdup("udp://127.0.0.1:18410?localaddr=127.0.0.1&fifo_size=44620&overrun_nonfatal=0&buffer_size=1048576");
 if(!resolved)return 2;filename=resolved;target=0;limit_seconds=strtod(argv[1],NULL);
 if(!isfinite(limit_seconds)||limit_seconds<0||(limit_seconds>0&&limit_seconds<1)||limit_seconds>60){free(resolved);return 2;}
 printf("PLAYER_MODE seconds=%.0f audio=%d\n",limit_seconds,use_audio);
 av_log_set_level(AV_LOG_WARNING);
 if(open_file(&vf)){fail("cannot read this media file");goto finish;}
 duration=vf->duration>0?(double)vf->duration/AV_TIME_BASE:0;
 media_zero=vf->start_time==AV_NOPTS_VALUE?0:(double)vf->start_time/AV_TIME_BASE;
 if(vf->start_time==AV_NOPTS_VALUE){
  /* NOFILLIN leaves both context and stream starts unset. Preserve the first
   * packet and use its real PES timestamp, never a zero playback epoch. */
  prefetched=av_packet_alloc();
  if(!prefetched||av_read_frame(vf,prefetched)<0||prefetched->pts==AV_NOPTS_VALUE||prefetched->stream_index<0||prefetched->stream_index>=(int)vf->nb_streams){fail("live timestamp base unavailable");goto finish;}
  media_zero=prefetched->pts*av_q2d(vf->streams[prefetched->stream_index]->time_base);
  if(!isfinite(media_zero)){fail("invalid live timestamp base");goto finish;}
  printf("PLAYER_TIMESTAMP_BASE source=first_PES value=%.6f\n",media_zero);
 }

 video_index=av_find_best_stream(vf,AVMEDIA_TYPE_VIDEO,-1,-1,NULL,0);
 audio_index=use_audio?av_find_best_stream(vf,AVMEDIA_TYPE_AUDIO,-1,-1,NULL,0):-1;
 if(video_index<0){fail("no native DeX video stream");goto finish;}
 /* Bounded trials keep the absolute deadline. A session (0) keeps it only for
  * stream startup, as the accepted native USB player does. */
 if(limit_seconds==0)hard_deadline=0;
 if(vf->streams[video_index]->start_time!=AV_NOPTS_VALUE)target=fmax(0,vf->streams[video_index]->start_time*av_q2d(vf->streams[video_index]->time_base)-media_zero);
 double edge;if(live_edge(&edge)&&edge>target&&edge-target<10)target=fmax(target,edge-.080);
 if(duration&&target>=duration)target=0;
 position=target;save_state("Starting");
 if(video_index>=0){
  AVCodecParameters *v=vf->streams[video_index]->codecpar;
  int profile=v->profile&~FF_PROFILE_H264_CONSTRAINED;
  AVRational rate=av_guess_frame_rate(vf,vf->streams[video_index],NULL);
  if(v->codec_id!=AV_CODEC_ID_H264||v->width<=0||v->height<=0||v->width>1280||v->height>720||(v->width&15)||(v->height&1)||v->bits_per_raw_sample>8||abs(v->width*9-v->height*16)>32||av_q2d(rate)>30.01||
     (profile!=FF_PROFILE_H264_BASELINE&&profile!=FF_PROFILE_H264_MAIN&&profile!=FF_PROFILE_H264_EXTENDED&&profile!=FF_PROFILE_H264_HIGH)||
     (v->format!=AV_PIX_FMT_YUV420P&&v->format!=AV_PIX_FMT_YUVJ420P)){
   fail("Native DeX requires 16:9 H.264, up to 720p30, 8-bit 4:2:0.");goto finish;}
  const AVBitStreamFilter *filter=av_bsf_get_by_name("h264_mp4toannexb");
  if(!filter||av_bsf_alloc(filter,&bsf)<0||avcodec_parameters_copy(bsf->par_in,v)<0){fail("video converter");goto finish;}
  bsf->time_base_in=vf->streams[video_index]->time_base;
  if(av_bsf_init(bsf)<0){fail("video seek");goto finish;}
 }
 if(audio_index>=0){
  AVCodecParameters *p=vf->streams[audio_index]->codecpar;AVCodec *decoder=avcodec_find_decoder(p->codec_id);
  ac=decoder?avcodec_alloc_context3(decoder):NULL;
  if(!ac||avcodec_parameters_to_context(ac,p)<0||avcodec_open2(ac,decoder,NULL)<0){fail("unsupported audio codec");goto finish;}
  audio_fd=connect_local(DA_SOCKET);if(audio_fd<0){fail("audio service unavailable");goto finish;}
 }else{atomic_store(&audio_ready,1);atomic_store(&audio_finished,1);}
 if(video_index>=0){
  AVCodecParameters *v=vf->streams[video_index]->codecpar;
  /* Decode-order output is correct only without picture reordering. Samsung's
   * captured SPS uses POC type 2 with max_num_reorder_frames 0 (video_delay 0). */
  int low_delay=0;
  printf("PLAYER_DECODER_OUTPUT requested=%s video_delay=%d\n",low_delay?"low-delay":"display-order",v->video_delay);
  video_fd=connect_local(RTK_SOCKET);rtk_msg m={.magic=RTK_MAGIC,.type=RTK_INIT,.size=low_delay?RTK_INIT_LOW_DELAY:0,.width=v->width,.height=v->height,.flags=((v->width>1280?1280:v->width)<<16)|(v->height>720?720:v->height)};
  if(video_fd<0||io(video_fd,&m,sizeof m,1)||receive_fd(video_fd,&m,&control_fd)||m.type!=RTK_ACK){fail("hardware decoder startup");goto finish;}
  printf("DOVEDEX_DIRECT_HARDWARE H264 %dx%d output_max=1280x720 CPU_video_decode=0\n",v->width,v->height);
 }else atomic_store(&video_finished,1);
 FILE *pidfile=fopen("/tmp/doveplayer/core.pid","w");if(pidfile){fprintf(pidfile,"%ld\n",(long)getpid());fclose(pidfile);}
 pthread_t at,vt,rt;int a_started=0,v_started=0,r_started=0;
 if(audio_index>=0){if(pthread_create(&at,NULL,audio_loop,NULL)){fail("audio thread");}else a_started=1;}
 if(audio_index>=0){
  double ready_by=now()+8;
  while(!atomic_load(&audio_ready)&&!atomic_load(&failed)&&now()<ready_by)usleep(1000);
  if(!atomic_load(&audio_ready))fail("audio startup deadline");
 }
 if(video_index>=0&&!atomic_load(&failed)){
  if(pthread_create(&rt,NULL,receive_video,NULL))fail("display thread");else r_started=1;
  if(pthread_create(&vt,NULL,send_video,NULL))fail("video feed thread");else v_started=1;
 }
 /* The separate GTK input window owns keyboard/touchpad normally. */
 double beginning=now(),report=0;

 save_state("Playing");
 while(!atomic_load(&stopping)&&!action){
  if(atomic_load(&video_finished)&&atomic_load(&audio_finished))break;
  if(!access(stop_path,F_OK)||(hard_deadline&&now()>hard_deadline))action=20;
  if(limit_seconds>0&&now()-beginning>limit_seconds+45&&!action){fail("playback deadline");break;}
  if(now()-report>=.25){save_state("Playing");report=now();}
  usleep(10000);
 }
 atomic_store(&stopping,1);
 if(video_fd>=0)shutdown(video_fd,SHUT_RDWR);
 if(control_fd>=0)shutdown(control_fd,SHUT_RDWR);
 if(audio_fd>=0)shutdown(audio_fd,SHUT_RDWR);
 if(v_started)pthread_join(vt,NULL);
 if(r_started)pthread_join(rt,NULL);
 if(a_started)pthread_join(at,NULL);
 end_audio_queue();
 for(unsigned i=aq_read;i<aq_write;i++)av_packet_free(&aq[i%128]);
 unlink("/tmp/doveplayer/core.pid");
finish:
 if(video_fd>=0)close(video_fd);
 if(control_fd>=0)close(control_fd);
 if(audio_fd>=0)close(audio_fd);
 av_bsf_free(&bsf);avcodec_free_context(&ac);av_packet_free(&prefetched);avformat_close_input(&vf);free(resolved);
 printf("DOVEDEX_DIRECT_PLAYER_RESULT shown=%u dropped=%u packets=%u audio_blocks=%u max_gap_ms=%.3f max_late_ms=%.3f position=%.3f failed=%d action=%d\n",shown,dropped,packets,audio_blocks,max_gap*1000,max_late*1000,position,atomic_load(&failed),action);
 save_state(atomic_load(&failed)?"Error":action==21?"Paused":action?"Stopped":"Finished");
 return atomic_load(&failed)?1:action==21?21:0;
}
