/* Public MiMo wire format: fragmented SSE; each audio.data is individually
 * base64 encoded, but consecutive events can split a little-endian PCM sample.
 * No global state; the sink is an actual I2S writer or a host-test recorder. */
#include "direct_tts_stream.h"
#include "duck_json.h"
#include "esp_log.h"
#include <string.h>

#ifndef ESP_LOGW
#define ESP_LOGW(...) do { } while (0)
#endif

void duck_tts_stream_init(duck_tts_stream_t *s,char *buf,duck_tts_write16_fn fn,void *ctx)
{
    *s=(duck_tts_stream_t){.event=buf,.write16=fn,.context=ctx};
}

static esp_err_t flush(duck_tts_stream_t *s)
{
    if (!s->buffered) return ESP_OK;
    const size_t samples = s->buffered;
    esp_err_t e=s->write16(s->context,s->batch,samples);
    s->buffered=0;
    if(e!=ESP_OK)
        ESP_LOGW("duck.voice", "PCM sink failed err=%d samples=%u total_pcm=%u",
                 (int)e, (unsigned)samples, (unsigned)s->total_pcm);
    return e;
}

static esp_err_t sample(duck_tts_stream_t *s,int16_t value)
{
    /* 24 -> 16 kHz rational area averaging. Each 3 input sample intervals
     * yield 2 output intervals: (2*a+b)/3 and (b+2*c)/3. Keep phase across
     * events; unlike just changing LRCLK this preserves playback duration. */
    if (s->phase==0) {s->previous=value;s->phase=1;return ESP_OK;}
    if (s->phase==1) {
        s->batch[s->buffered++]=(int16_t)((2*(int32_t)s->previous+value)/3);
        s->previous=value;s->phase=2;
    } else {
        s->batch[s->buffered++]=(int16_t)(((int32_t)s->previous+2*(int32_t)value)/3);
        s->phase=0;
    }
    return s->buffered==sizeof(s->batch)/sizeof(s->batch[0])?flush(s):ESP_OK;
}

static esp_err_t pcm_byte(duck_tts_stream_t *s,uint8_t x)
{
    if (!s->odd) {s->low=x;s->odd=true;return ESP_OK;}
    s->odd=false;
    int32_t raw=(int32_t)s->low+256*(int32_t)x;
    return sample(s,(int16_t)(raw>=32768?raw-65536:raw));
}

static int digit64(unsigned char c)
{
    if(c>='A'&&c<='Z')return c-'A';
    if(c>='a'&&c<='z')return c-'a'+26;
    if(c>='0'&&c<='9')return c-'0'+52;
    return c=='+'?62:c=='/'?63:-1;
}

static esp_err_t validate64(const char *value,size_t block_cap,bool whole_samples,size_t *decoded)
{
    size_t n=strlen(value);
    if(n<4 || (n&3))return ESP_ERR_INVALID_RESPONSE;
    size_t pad=(size_t)(value[n-1]=='=')+(size_t)(value[n-2]=='=');
    size_t bytes=n/4*3-pad;
    if(bytes>block_cap)return ESP_ERR_INVALID_SIZE;
    if(whole_samples && (bytes&1u))return ESP_ERR_INVALID_RESPONSE;
    /* Validate the complete event, including canonical padding bits, before
     * handing any of it to the speaker. Whitespace/data: URLs are invalid. */
    for(size_t i=0;i<n-pad;i++)if(digit64((unsigned char)value[i])<0)return ESP_ERR_INVALID_RESPONSE;
    for(size_t i=n-pad;i<n;i++)if(value[i]!='=')return ESP_ERR_INVALID_RESPONSE;
    if((pad==1&&(digit64((unsigned char)value[n-2])&3)) ||
       (pad==2&&(digit64((unsigned char)value[n-3])&15)))return ESP_ERR_INVALID_RESPONSE;
    *decoded=bytes;
    return ESP_OK;
}

esp_err_t duck_tts_pcm_decode_in_place(char *value,size_t cap,size_t *bytes)
{
    esp_err_t e=validate64(value,cap,true,bytes);
    if(e!=ESP_OK)return e;
    uint8_t *out=(uint8_t *)value;
    const size_t n=strlen(value);
    for(size_t i=0;i<n;i+=4){
        int a=digit64(value[i]), b=digit64(value[i+1]);
        *out++=(uint8_t)((a<<2)|(b>>4));
        if(value[i+2]=='=')break;
        int c=digit64(value[i+2]);
        *out++=(uint8_t)((b<<4)|(c>>2));
        if(value[i+3]=='=')break;
        *out++=(uint8_t)((c<<6)|digit64(value[i+3]));
    }
    return ESP_OK;
}

esp_err_t duck_tts_pcm_feed64(duck_tts_stream_t *s,const char *value,size_t block_cap,size_t total_cap,bool whole_samples)
{
    if(s->done)return ESP_ERR_INVALID_RESPONSE;
    size_t bytes;
    esp_err_t valid=validate64(value,block_cap,whole_samples,&bytes);
    if(valid!=ESP_OK)return valid;
    if(s->total_pcm>total_cap || bytes>total_cap-s->total_pcm)return ESP_ERR_INVALID_SIZE;
    const size_t n=strlen(value);
    s->total_pcm+=bytes;
    for(size_t i=0;i<n;i+=4) {
        int a=digit64(value[i]), b=digit64(value[i+1]);
        esp_err_t e=pcm_byte(s,(uint8_t)((a<<2)|(b>>4)));
        if(e!=ESP_OK)return e;
        if(value[i+2]=='=')break;
        int c=digit64(value[i+2]);
        e=pcm_byte(s,(uint8_t)((b<<4)|(c>>2))); if(e!=ESP_OK)return e;
        if(value[i+3]=='=')break;
        e=pcm_byte(s,(uint8_t)((c<<6)|digit64(value[i+3]))); if(e!=ESP_OK)return e;
    }
    return whole_samples?flush(s):ESP_OK;
}

esp_err_t duck_tts_pcm_feed_raw(duck_tts_stream_t *s,const uint8_t *bytes,size_t n,size_t total_cap)
{
    if(!bytes || !n || (n&1u) || s->done || s->odd)return ESP_ERR_INVALID_RESPONSE;
    if(s->total_pcm>total_cap || n>total_cap-s->total_pcm)return ESP_ERR_INVALID_SIZE;
    s->total_pcm+=n;
    for(size_t i=0;i<n;i+=2){
        const int32_t raw=(int32_t)bytes[i]+256*(int32_t)bytes[i+1];
        esp_err_t e=sample(s,(int16_t)(raw>=32768?raw-65536:raw));
        if(e!=ESP_OK)return e;
    }
    return flush(s); /* Publish short events too, without resetting sample phase. */
}

esp_err_t duck_tts_pcm_finish(duck_tts_stream_t *s)
{
    if(s->done || !s->total_pcm || s->odd)return ESP_ERR_INVALID_RESPONSE;
    /* Round 2/3 frame count to nearest; one leftover source sample is audible. */
    if(s->phase==1)s->batch[s->buffered++]=s->previous;
    esp_err_t e=flush(s);
    if(e==ESP_OK)s->done=true;
    return e;
}

static esp_err_t block(duck_tts_stream_t *s)
{
    s->event[s->used]=0;
    char *line=s->event,*out=s->event;
    bool has_data=false,event_name=false,is_error=false;
    while(line && *line) {
        char *next=strchr(line,'\n');if(next)*next++=0;
        if(!strncmp(line,"event:",6)) {
            if(event_name)return ESP_ERR_INVALID_RESPONSE;
            event_name=true;char *v=line+6;while(*v==' '||*v=='\t')v++;
            char *end=v+strlen(v);while(end>v&&(end[-1]==' '||end[-1]=='\t'))*--end=0;
            is_error=!strcmp(v,"error");
        } else if(!strncmp(line,"data:",5)) {
            char *v=line+5; if(*v==' ')v++;
            size_t len=strlen(v); if(has_data)*out++='\n';
            memmove(out,v,len);out+=len;has_data=true;
        } /* SSE comments, ids and other transport fields carry no audio. */
        line=next;
    }
    *out=0;
    if(is_error)return ESP_ERR_INVALID_RESPONSE;
    if(!has_data || out==s->event)return ESP_OK;
    char *p=s->event;while(*p==' '||*p=='\t'||*p=='\n')++p;
    while(out>p&&(out[-1]==' '||out[-1]=='\t'||out[-1]=='\n'))*--out=0;
    if(!strcmp(p,"[DONE]"))return duck_tts_pcm_finish(s);
    cJSON *root=duck_port_parse_json(p);
    esp_err_t e=ESP_ERR_INVALID_RESPONSE;
    if(!cJSON_IsObject(root))goto end;
    const cJSON *error=cJSON_GetObjectItemCaseSensitive(root,"error");
    if(error&&!cJSON_IsNull(error))goto end;
    const cJSON *choices=cJSON_GetObjectItemCaseSensitive(root,"choices");
    if(!choices || (cJSON_IsArray(choices)&&!choices->child)) {e=ESP_OK;goto end;} /* usage/metadata */
    if(!cJSON_IsArray(choices) || !cJSON_IsObject(choices->child))goto end;
    const cJSON *first=choices->child,*delta=cJSON_GetObjectItemCaseSensitive(first,"delta");
    if(delta && !cJSON_IsObject(delta) && !cJSON_IsNull(delta))goto end;
    const cJSON *part=cJSON_GetObjectItemCaseSensitive(delta,"audio");
    if(part && !cJSON_IsObject(part) && !cJSON_IsNull(part))goto end;
    const cJSON *data=cJSON_GetObjectItemCaseSensitive(part,"data");
    const cJSON *reason=cJSON_GetObjectItemCaseSensitive(first,"finish_reason");
    if(data && !cJSON_IsString(data))goto end;
    if(reason && !cJSON_IsNull(reason) && !cJSON_IsString(reason))goto end;
    const char *finish=cJSON_GetStringValue(reason);
    if(finish && (!strcmp(finish,"length") || !strcmp(finish,"error") || !strcmp(finish,"content_filter")))goto end;
    e=data && data->valuestring[0]?duck_tts_pcm_feed64(s,data->valuestring,DUCK_TTS_PCM_CAP,DUCK_TTS_PCM_CAP,false):ESP_OK;
    if(e==ESP_OK && finish && *finish)e=duck_tts_pcm_finish(s);
end:
    cJSON_Delete(root);return e;
}

esp_err_t duck_tts_stream_feed(duck_tts_stream_t *s,const char *bytes,size_t n)
{
    if(!s || !s->event || !s->write16 || (!bytes&&n))return ESP_ERR_INVALID_ARG;
    if(s->failed)return ESP_ERR_INVALID_STATE;
    for(size_t i=0;i<n&&!s->done;i++){
        unsigned char c=(unsigned char)bytes[i];
        if(s->skip_lf) {s->skip_lf=false;if(c=='\n')continue;}
        if(c=='\r'||c=='\n'){
            s->skip_lf=c=='\r';
            if(s->line_start==s->used){
                esp_err_t e=block(s);s->used=s->line_start=0;
                if(e!=ESP_OK){
                    ESP_LOGW("duck.voice", "SSE PCM block failed err=%d total_pcm=%u",
                             (int)e, (unsigned)s->total_pcm);
                    s->failed=true;return e;
                }
                continue;
            }
            c='\n';
        } else if(c<32 && c!='\t'){s->failed=true;return ESP_ERR_INVALID_RESPONSE;}
        if(s->used>=DUCK_TTS_EVENT_CAP){s->failed=true;return ESP_ERR_INVALID_SIZE;}
        s->event[s->used++]=(char)c;
        if(c=='\n')s->line_start=s->used;
    }
    return ESP_OK;
}

esp_err_t duck_tts_stream_finish(duck_tts_stream_t *s)
{
    if(!s || s->failed)return ESP_ERR_INVALID_RESPONSE;
    if(!s->done && s->used){
        esp_err_t e=block(s);
        if(e!=ESP_OK){
            ESP_LOGW("duck.voice", "SSE PCM final block failed err=%d total_pcm=%u",
                     (int)e, (unsigned)s->total_pcm);
            s->failed=true;return e;
        }
    }
    if(s->done)return ESP_OK;
    ESP_LOGW("duck.voice", "SSE PCM missing terminal event total_pcm=%u used=%u",
             (unsigned)s->total_pcm, (unsigned)s->used);
    s->failed=true;return ESP_ERR_INVALID_RESPONSE;
}
