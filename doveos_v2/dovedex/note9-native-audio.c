/* SPDX-License-Identifier: GPL-2.0-or-later
 * Audio-only demux/decoder for Samsung's negotiated USB MPEG-TS/AAC.
 * FFmpeg AAC + swresample follows the accepted legacy live_player.c path.
 * Never opens a video decoder, display, mixer or phone capture permission.
 */
#define _GNU_SOURCE
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <poll.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <time.h>
#include <stdlib.h>
#include <math.h>
static volatile sig_atomic_t stopped;
static int fd=-1,bad_input;
static double deadline,startup_deadline,last_media;
static uint64_t samples,nonzero;static unsigned peak;
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9;}
static void stop(int sig){(void)sig;stopped=1;}
static int interrupted(void *p){(void)p;return stopped||bad_input||now()>deadline||(last_media?now()-last_media>20:now()>startup_deadline);}
static int read_ts(void *p,uint8_t *out,int n){
 (void)p;static uint8_t data[65536];static size_t used,at;
 while(at==used){
  if(interrupted(NULL))return AVERROR_EXIT;
  struct pollfd f={fd,POLLIN,0};int ready=poll(&f,1,250);
  if(ready<0&&errno==EINTR)continue;
  if(ready<0)return AVERROR(errno);if(!ready)continue;
  ssize_t count=recv(fd,data,sizeof data,MSG_TRUNC);
  if(count<0&&errno==EINTR)continue;
  if(count<=0||count>(ssize_t)sizeof data||count%188){bad_input=1;return AVERROR_INVALIDDATA;}
  for(ssize_t i=0;i<count;i+=188)if(data[i]!=0x47){bad_input=1;return AVERROR_INVALIDDATA;}
  used=(size_t)count;at=0;last_media=now();
 }
 size_t size=used-at;if(size>(size_t)n)size=n;
 memcpy(out,data+at,size);at+=size;return (int)size;
}
static int write_pcm(const uint8_t *p,size_t n){
 double end=now()+1;
 while(n&&!stopped){
  struct pollfd f={STDOUT_FILENO,POLLOUT,0};int ready=poll(&f,1,100);
  if(ready<0&&errno==EINTR)continue;
  if(ready<0||now()>end)return -1;if(!ready)continue;
  ssize_t count=write(STDOUT_FILENO,p,n);
  if(count<0&&(errno==EINTR||errno==EAGAIN))continue;if(count<=0)return -1;
  p+=count;n-=count;
 }return n?-1:0;
}
int main(int argc,char **argv){
 const char *path="/tmp/dovedex-usb-bridge/audio.sock";
 int speaker_sync=argc==2&&!strcmp(argv[1],"--speaker-sync");
 if(argc!=1&&!speaker_sync)return 2;
 struct sigaction sa={0};sa.sa_handler=stop;sigemptyset(&sa.sa_mask);
 sigaction(SIGTERM,&sa,NULL);sigaction(SIGINT,&sa,NULL);signal(SIGPIPE,SIG_IGN);
 struct stat output_stat;
 if(!fstat(STDOUT_FILENO,&output_stat)&&S_ISFIFO(output_stat.st_mode)){
  int previous=fcntl(STDOUT_FILENO,F_GETPIPE_SZ);
  int bounded=fcntl(STDOUT_FILENO,F_SETPIPE_SZ,4096);
  if(bounded!=4096){perror("native audio FIFO bound");return 4;}
  fprintf(stderr,"ANDROID_DEVICE_NATIVE_AUDIO_FIFO old_bytes=%d new_bytes=%d max_pcm_ms=21.34\n",previous,bounded);
 }
 fcntl(STDOUT_FILENO,F_SETFL,fcntl(STDOUT_FILENO,F_GETFL)|O_NONBLOCK);
 umask(077);fd=socket(AF_UNIX,SOCK_DGRAM|SOCK_CLOEXEC,0);if(fd<0)return 3;
 struct sockaddr_un a={.sun_family=AF_UNIX};strcpy(a.sun_path,path);
 /* Never unlink a pre-existing listener owned by another session. */
 if(bind(fd,(struct sockaddr*)&a,sizeof a)){perror("native audio bind");close(fd);return 3;}
 int size=262144;setsockopt(fd,SOL_SOCKET,SO_RCVBUF,&size,sizeof size);
 last_media=0;deadline=now()+1810;startup_deadline=now()+100;
 fprintf(stderr,"ANDROID_DEVICE_NATIVE_AUDIO_LISTENING AAC_ONLY=1 NO_VIDEO_DECODER=1\n");
 int result=4,index=-1;AVFormatContext *format=avformat_alloc_context();AVCodecContext *codec=NULL;
 AVPacket *packet=av_packet_alloc();AVFrame *frame=av_frame_alloc();SwrContext *swr=NULL;
 uint8_t *buffer=av_malloc(4096);AVIOContext *input=NULL;
 if(!format||!packet||!frame||!buffer)goto done;
 input=avio_alloc_context(buffer,4096,0,NULL,read_ts,NULL,NULL);if(!input)goto done;
 buffer=NULL;format->pb=input;format->flags|=AVFMT_FLAG_CUSTOM_IO;
 format->interrupt_callback=(AVIOInterruptCB){interrupted,NULL};
 AVDictionary *opts=NULL;av_dict_set(&opts,"probesize","65536",0);av_dict_set(&opts,"analyzeduration","0",0);
 int rc=avformat_open_input(&format,NULL,av_find_input_format("mpegts"),&opts);av_dict_free(&opts);
 if(rc<0)goto done;
 /* PMT creates stream parameters during read; no find_stream_info that could
  * open a video decoder while probing. Only AAC is ever opened below. */
 while(!interrupted(NULL)&&(rc=av_read_frame(format,packet))>=0){
  /* The separate scrcpy session owns video. Drop known video streams in
   * the demuxer as soon as PMT identifies them, avoiding video PES assembly
   * and unnecessary queueing in this audio-only path. */
  for(unsigned i=0;i<format->nb_streams;i++)if(format->streams[i]->codecpar->codec_type==AVMEDIA_TYPE_VIDEO)format->streams[i]->discard=AVDISCARD_ALL;
  if(packet->size<0||packet->size>1048576)goto done;
  if(index<0&&format->streams[packet->stream_index]->codecpar->codec_id==AV_CODEC_ID_AAC){
   index=packet->stream_index;const AVCodec *decoder=avcodec_find_decoder(AV_CODEC_ID_AAC);
   codec=avcodec_alloc_context3(decoder);
   if(!codec||avcodec_parameters_to_context(codec,format->streams[index]->codecpar)<0||avcodec_open2(codec,decoder,NULL)<0)goto done;
  }
  if(packet->stream_index!=index){av_packet_unref(packet);continue;}
  rc=avcodec_send_packet(codec,packet);av_packet_unref(packet);
  if(rc<0)goto done;
  while(avcodec_receive_frame(codec,frame)==0){
   if(frame->sample_rate<8000||frame->sample_rate>192000||frame->channels<1||frame->channels>8||frame->nb_samples>16384)goto done;
   if(!swr){
    int64_t layout=frame->channel_layout?(int64_t)frame->channel_layout:av_get_default_channel_layout(frame->channels);
    swr=swr_alloc_set_opts(NULL,AV_CH_LAYOUT_STEREO,AV_SAMPLE_FMT_S16,48000,layout,frame->format,frame->sample_rate,0,NULL);
    if(!swr||swr_init(swr)<0)goto done;
    fprintf(stderr,"ANDROID_DEVICE_NATIVE_AUDIO_DECODING source_rate=%d channels=%d output=48000_stereo_S16\n",frame->sample_rate,frame->channels);
    if(speaker_sync){
     double until=now()+5;
     while(access("/tmp/dovedex-usb-bridge/owned-session/audio/speaker.ready",F_OK)){
      if(stopped||now()>until)goto done;
      struct timespec pause={0,50000000};nanosleep(&pause,NULL);
     }
    }
   }
   int cap=(int)av_rescale_rnd(swr_get_delay(swr,frame->sample_rate)+frame->nb_samples,48000,frame->sample_rate,AV_ROUND_UP);
   if(cap<=0||cap>32768)goto done;
   uint8_t *pcm=av_malloc((size_t)cap*4);if(!pcm)goto done;
   int count=swr_convert(swr,&pcm,cap,(const uint8_t**)frame->extended_data,frame->nb_samples);
   if(count<0){av_free(pcm);goto done;}
   const int16_t *v=(const int16_t*)pcm;
   for(int i=0;i<count*2;i++){int magnitude=v[i]<0?-v[i]:v[i];if(magnitude){nonzero++;if((unsigned)magnitude>peak)peak=magnitude;}}
   samples+=(uint64_t)count;
   if(write_pcm(pcm,(size_t)count*4)){fprintf(stderr,"ANDROID_DEVICE_NATIVE_AUDIO_PCM_WRITE_FAILED errno=%d\n",errno);av_free(pcm);goto done;}
   av_free(pcm);av_frame_unref(frame);
  }
 }
 result=stopped?0:4;
done:
 fprintf(stderr,"ANDROID_DEVICE_NATIVE_AUDIO_END samples=%llu nonzero=%llu peak=%u stopped=%d result=%d\n",(unsigned long long)samples,(unsigned long long)nonzero,peak,(int)stopped,result);
 swr_free(&swr);av_frame_free(&frame);av_packet_free(&packet);avcodec_free_context(&codec);
 avformat_close_input(&format);if(input){av_freep(&input->buffer);avio_context_free(&input);}av_free(buffer);
 close(fd);unlink(path);return result;
}
