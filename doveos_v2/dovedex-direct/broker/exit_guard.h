/* Private offline candidate. Keep the live broker PID/display lease until
 * both VOUT and OMX have retired. Failure deliberately requires recovery;
 * never resume the GPU against hardware whose ownership is uncertain. */
#ifndef DEX_TEARDOWN_SECONDS
#define DEX_TEARDOWN_SECONDS 8
#endif
static volatile sig_atomic_t teardown_expired;
static void teardown_timeout(int ignored){
 (void)ignored;
 const char message[]="DOVEPLAYER_TEARDOWN_RETAINED resume_withheld=1\n";
 teardown_expired=1;
 alarm(0);
 signal(SIGTERM,SIG_IGN);signal(SIGINT,SIG_IGN);
 /* Also used as SIGALRM handler: only async-signal-safe operations here. */
 ssize_t written=write(STDERR_FILENO,message,sizeof message-1);(void)written;
 /* SIGALRM may arrive on a vendor thread. Let it return; the main thread
  * checks this flag after every vendor call before advancing or releasing. */
}
static void retain_hardware(int ignored){
 teardown_timeout(ignored);
 for(;;)pause();
}
static int close_omx_checked(void){
 if(teardown_expired)return -1;
 if(!component)return 0;
 puts("DOVEPLAYER_TEARDOWN_OMX_IDLE");
 if(component->SendCommand(component,OMX_CommandStateSet,OMX_StateIdle,NULL)!=OMX_ErrorNone || teardown_expired)return -1;
 if(wait_state(OMX_StateIdle) || teardown_expired)return -1;
 puts("DOVEPLAYER_TEARDOWN_OMX_LOADED");
 if(component->SendCommand(component,OMX_CommandStateSet,OMX_StateLoaded,NULL)!=OMX_ErrorNone || teardown_expired)return -1;
 for(unsigned p=0;p<2;p++)for(unsigned i=0;i<ports[p].nBufferCountActual;i++){
  OMX_BUFFERHEADERTYPE **slot=p?&out[i]:&in[i];
  if(*slot){
   if(teardown_expired || component->FreeBuffer(component,p,*slot)!=OMX_ErrorNone || teardown_expired)return -1;
   *slot=NULL;
  }
 }
 if(wait_state(OMX_StateLoaded) || teardown_expired)return -1;
 puts("DOVEPLAYER_TEARDOWN_OMX_DEINIT");
 if(component->ComponentDeInit(component)!=OMX_ErrorNone || teardown_expired)return -1;
 component=NULL;
 return 0;
}
static void close_hardware(void){
 struct sigaction action={0};
 action.sa_handler=teardown_timeout;sigemptyset(&action.sa_mask);
 if(sigaction(SIGALRM,&action,NULL))retain_hardware(0);
 alarm(DEX_TEARDOWN_SECONDS);
 if(cursor_quiesce())retain_hardware(0);
 puts("DOVEPLAYER_TEARDOWN_VOUT");
 output_close();
 if(teardown_expired || close_omx_checked() || teardown_expired)retain_hardware(0);
 alarm(0);
 puts("DOVEPLAYER_TEARDOWN_COMPLETE");
 release_display();
 cursor_guard_release();
}
