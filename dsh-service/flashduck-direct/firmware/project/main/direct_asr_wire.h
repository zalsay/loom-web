#pragma once
/* Pure wire/capture helpers, shared with host tests. No I/O. */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define DUCK_ASR_HZ 16000u
#define DUCK_ASR_SAMPLES (4u * DUCK_ASR_HZ)
#define DUCK_ASR_WAV_SIZE (44u + DUCK_ASR_SAMPLES * 2u)
/* First, drop the whole recognizer frame already in flight when USB armed us.
 * Then drain more than the CAM RX driver's 6 x 240-sample DMA backlog. Thus an
 * explicit turn has NO pre-roll, including data captured while listen was idle. */
#define DUCK_ASR_DRAIN_SAMPLES 1920u

static inline void duck_asr_u16(uint8_t *p, uint16_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static inline void duck_asr_u32(uint8_t *p, uint32_t v) { duck_asr_u16(p,(uint16_t)v); duck_asr_u16(p+2,(uint16_t)(v>>16)); }
static inline void duck_asr_wav_header(uint8_t *p)
{
    memcpy(p,"RIFF",4); duck_asr_u32(p+4,DUCK_ASR_WAV_SIZE-8); memcpy(p+8,"WAVEfmt ",8);
    duck_asr_u32(p+16,16); duck_asr_u16(p+20,1); duck_asr_u16(p+22,1);
    duck_asr_u32(p+24,DUCK_ASR_HZ); duck_asr_u32(p+28,DUCK_ASR_HZ*2); duck_asr_u16(p+32,2);
    duck_asr_u16(p+34,16); memcpy(p+36,"data",4); duck_asr_u32(p+40,DUCK_ASR_SAMPLES*2);
}
static inline void duck_asr_uuid(char out[37], uint8_t raw[16])
{
    static const char hex[]="0123456789abcdef";
    raw[6]=(raw[6]&15u)|0x40u; raw[8]=(raw[8]&0x3fu)|0x80u;
    size_t j=0;
    for(size_t i=0;i<16;i++) {
        if(i==4||i==6||i==8||i==10) out[j++]='-';
        out[j++]=hex[raw[i]>>4]; out[j++]=hex[raw[i]&15];
    }
    out[j]=0;
}
static inline int duck_asr_prefix(char *out,size_t cap,const char *boundary)
{
    return snprintf(out,cap,"--%s\r\nContent-Disposition: form-data; name=\"language\"\r\n\r\nzh\r\n"
        "--%s\r\nContent-Disposition: form-data; name=\"response_format\"\r\n\r\njson\r\n"
        "--%s\r\nContent-Disposition: form-data; name=\"audio\"; filename=\"audio.wav\"\r\n"
        "Content-Type: audio/wav\r\n\r\n",boundary,boundary,boundary);
}
static inline size_t duck_asr_append(uint8_t *wav,size_t *written,size_t *drain,const int16_t *pcm,size_t count)
{
    const size_t skip=*drain<count?*drain:count;
    *drain-=skip; pcm+=skip; count-=skip;
    if(count>DUCK_ASR_SAMPLES-*written) count=DUCK_ASR_SAMPLES-*written;
    uint8_t *dst=wav+44+2*(*written);
    for(size_t i=0;i<count;i++) duck_asr_u16(dst+2*i,(uint16_t)pcm[i]);
    *written+=count;
    return *written;
}
