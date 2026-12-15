/* Included by test-responses-voice.py. The real transport, provider, validation,
 * Base64 decoder and SSE parser run against a fragmented fake TLS peer. */
#include "direct_tts.h"
#define SSE_TYPE "Content-Type: text/event-stream\r\n"
#define META(model,text,token) "event: meta\ndata: {\"response\":" model ",\"transcript\":\"" text "\",\"continuation\":\"" token "\"}\n\n"
#define ANSWER DONE "[" MSG "]}"
#define FIRST META(ANSWER,"test","")
#define BLOCK "event: audio\ndata: AQIDBA==\n\n"
#define END_EVENT "event: done\ndata: {}\n\n"
#define TOKEN "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
static unsigned pushes, finishes;
static bool successful, fail_sink, stop_key, live_before_end;
static size_t played;

esp_err_t direct_tts_stream_push(const uint8_t *pcm,size_t n,int64_t until,bool (*running)(int64_t)){
    assert(tls_open && running(until) && n && n<=3072 && !(n&1));
    if(!pushes)live_before_end=rx<nr;
    pushes++;played+=n;
    if(n==4)assert(!memcmp(pcm,"\1\2\3\4",4));
    return fail_sink?ESP_FAIL:ESP_OK;
}
esp_err_t direct_tts_stream_end(bool ok,bool *stopped){
    assert(pushes && !finishes && tls_open);finishes++;successful=ok;*stopped=stop_key;
    return ok?ESP_OK:ESP_FAIL;
}
static void sse_body(const char *payload,int chunk){
    size_t len=strlen(payload);
    if(!chunk){headers(200,SSE_TYPE,NULL,len);memcpy(response+nr,payload,len);nr+=len;return;}
    nr=(size_t)snprintf((char *)response,sizeof(response),"HTTP/1.1 200 OK\r\n" SSE_TYPE "%sConnection: close\r\n\r\n",
                        chunk>0?"Transfer-Encoding: chunked\r\n":"");
    if(chunk<0){memcpy(response+nr,payload,len);nr+=len;return;}
    for(size_t off=0;off<len;){
        size_t n=len-off<(size_t)chunk?len-off:(size_t)chunk;
        assert(nr+16+n<sizeof(response));
        nr+=(size_t)sprintf((char *)response+nr,"%zx\r\n",n);
        memcpy(response+nr,payload+off,n);nr+=n;off+=n;
        memcpy(response+nr,"\r\n",2);nr+=2;
    }
    memcpy(response+nr,"0\r\n\r\n",5);nr+=5;
}
static void reset_reader(void){
    tx=rx=0;clock_us=0;pushes=finishes=0;played=0;live_before_end=successful=false;
}
static void run_stream(int expected,unsigned count){
    reset_reader();uint8_t *wav=new_wav();duck_voice_result_t *out=NULL;
    const unsigned opened=connects;
    int code=duck_port_voice_run(&wav,active,direct_voice_exchange,&out);
    assert(code==expected && !wav && !tls_open && connects==opened+1);
    request[tx]=0;
    assert(strstr((char *)request,"\r\nAccept: text/event-stream; profile=flashduck-voice-v1\r\n"));
    assert(strstr((char *)request,"\"audio_format\":\"opus\"") && strstr((char *)request,"\"audio_model\":\"duck\""));
    assert(pushes==count && finishes==(count!=0));
    assert(successful==(expected==200));
    if(expected==200){
        assert(out && out->playout==(stop_key?DUCK_STREAM_STOPPED:DUCK_STREAM_PLAYED));
        assert(!strcmp(out->text.user,"test"));
        if(fail_cache_size)assert(!out->clip.data && !out->clip.bytes);
        else assert(out->clip.bytes==played);
        if(played==8)assert(!memcmp(out->clip.data,"\1\2\3\4\1\2\3\4",8));
    }else assert(!out);
    duck_voice_result_free(out);
}
static int stream_tool(const char *key,const char *body,const char *next,uint8_t **wav,bool (*fn)(int64_t),
                       int64_t deadline,duck_voice_step_t *step,duck_voice_metadata_t check,void *ctx){
    if(!steps++)sse_body(META(DONE "[" TOOL("call_a") "]}","test",TOKEN) END_EVENT,1);
    else{
        assert(steps==2 && !strcmp(next,TOKEN) && !*wav && !pushes && !finishes);
        sse_body(META(ANSWER,"","") BLOCK END_EVENT,3);
    }
    tx=rx=0;
    int rc=direct_voice_exchange(key,body,next,wav,fn,deadline,step,check,ctx);
    request[tx]=0;
    if(next)assert(!strstr((char *)request,"audio_format") && strstr((char *)request,"audio_continuation"));
    return rc;
}
int main(void){
    static const duck_ai_config_t config={.board_key_hex=BOARD_KEY};duck_port_llm_configure(&config);
    fragment=1;
    const int chunks[]={1,7,1030,0,-1};
    for(size_t i=0;i<sizeof(chunks)/sizeof(*chunks);i++){
        sse_body(FIRST BLOCK BLOCK END_EVENT,chunks[i]);run_stream(200,2);assert(live_before_end);
    }
    sse_body(FIRST BLOCK BLOCK END_EVENT,18);stop_key=true;run_stream(200,2);stop_key=false;
    fail_sink=true;run_stream(0,1);fail_sink=false;
    fragment=4096;
    sse_body(FIRST "event: audio\r\ndata: AQIDBA==\r\n\r\n" END_EVENT,8);run_stream(200,1);
    sse_body(FIRST BLOCK END_EVENT,3);nr--;run_stream(0,1);
    sse_body(FIRST BLOCK END_EVENT,4);response[nr-5]='Z';run_stream(0,1);
    sse_body(FIRST BLOCK END_EVENT,0);nr-=3;run_stream(0,1);
    sse_body(FIRST BLOCK END_EVENT,0);stall_rx_at=nr-strlen(BLOCK END_EVENT);read_stalls=700;
    run_stream(200,1);assert(clock_us>10000000);stall_rx_at=0;
    sse_body(FIRST BLOCK END_EVENT,0);stall_rx_at=nr-10;read_stalls=1000;cancel_at=1000000;
    run_stream(0,1);stall_rx_at=read_stalls=cancel_at=0;
    headers(502,"Content-Type: application/json\r\n",NULL,0);run_stream(502,0);
    headers(200,TYPE,NULL,10);run_stream(0,0);
    headers(200,SSE_TYPE,"Transfer-Encoding: chunked\r\n",100);run_stream(0,0);
    const char *bad[]={BLOCK END_EVENT,FIRST END_EVENT,FIRST FIRST BLOCK END_EVENT,
        FIRST "event: audio\ndata: AAAA\n\n" END_EVENT,FIRST "event: audio\ndata: AAB=\n\n" END_EVENT,
        FIRST "event: audio\ndata: AA!=\n\n" END_EVENT,META("{}","test","") BLOCK END_EVENT,
        META(ANSWER,"test",TOKEN) BLOCK END_EVENT,META(ANSWER,"","") BLOCK END_EVENT,
        META(DONE "[" TOOL("call_a") "]}","test",TOKEN) BLOCK END_EVENT};
    for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++){sse_body(bad[i],5);run_stream(0,0);}
    sse_body(FIRST BLOCK "event: error\ndata: {}\n\n",0);run_stream(0,1);
    sse_body(FIRST BLOCK,3);run_stream(0,1);
    sse_body(FIRST BLOCK END_EVENT END_EVENT,0);run_stream(0,1);
    char large[30000];size_t n=(size_t)sprintf(large,FIRST);
    for(int i=0;i<6;++i){n+=(size_t)sprintf(large+n,"event: audio\ndata: ");memset(large+n,'A',4096);n+=4096;large[n++]='\n';large[n++]='\n';}
    strcpy(large+n,END_EVENT);sse_body(large,2000);run_stream(200,6);assert(played==6*3072);
    fail_cache_size=32768;run_stream(200,6);fail_cache_size=0;
    static char max_body[20000000];size_t off=(size_t)sprintf(max_body,FIRST);
    for(int i=0;i<4687;i++){
        off+=(size_t)sprintf(max_body+off,"event: audio\ndata: ");
        size_t size=4096;memset(max_body+off,'A',size);off+=size;
        max_body[off++]='\n';max_body[off++]='\n';
    }
    off+=(size_t)sprintf(max_body+off,"event: audio\ndata: ");memset(max_body+off,'A',2048);off+=2048;max_body[off++]='\n';max_body[off++]='\n';
    strcpy(max_body+off,END_EVENT);sse_body(max_body,0);run_stream(200,4688);assert(played==14400000);
    strcpy(max_body+off,BLOCK END_EVENT);sse_body(max_body,0);run_stream(0,4688);
    n=(size_t)sprintf(large,FIRST "event: audio\ndata: ");memset(large+n,'A',4104);strcpy(large+n+4104,"\n\n" END_EVENT);
    sse_body(large,800);run_stream(0,0);
    reset_reader();uint8_t *wav=new_wav();duck_voice_result_t *out=NULL;
    assert(duck_port_voice_run(&wav,active,stream_tool,&out)==200);
    assert(out && !strcmp(out->text.user,"test") && out->playout==DUCK_STREAM_PLAYED && tools==1 && steps==2 && pushes==1);
    duck_voice_result_free(out);
    puts("PASS: Opus + SSE, playback before done, HTTP fragmentation, tool continuation, replay, failure and cancellation");
    return 0;
}
