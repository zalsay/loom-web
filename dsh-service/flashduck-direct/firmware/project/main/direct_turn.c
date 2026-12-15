#include "direct_turn.h"
#include "direct_app.h"
#include "direct_asr.h"
#include "direct_tts.h"
#include "direct_voice.h"
#include "direct_asr_wire.h"
#include "duck_port.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { IDLE, TRANSCRIBING, THINKING, SPEAKING, VOICE_CAPTURE, BARGE_CAPTURE, REPLY_PCM } turn_phase_t;
static turn_phase_t phase;
static const char *edu;
static atomic_bool last_failure;
static bool barge_offline;
static char last_reply[DUCK_REPLY_MAX + 1];
static bool wake_turn;
/* Agent task owns these, lending one immutable clip to the playback worker. */
static duck_voice_result_t *pending_reply;
static duck_voice_clip_t last_pcm;
static atomic_bool replay_available;

/* NULL = dormant/offline, markers = empty/busy, anything else = one owned
 * capture. A single atomic state arbitrates USB versus new wake offers. */
static uint8_t wake_ready_mark, wake_busy_mark, remote_voice_mark, remote_capture_mark;
static uint8_t remote_replay_mark, wav_busy_mark;
static _Atomic(uint8_t *) wake_slot;

bool direct_turn_offer_remote_replay(void)
{
    if (!atomic_load(&replay_available) || !direct_app_ai_active() || direct_voice_wake_in_progress()) return false;
    uint8_t *idle = atomic_load(&wake_slot);
    return (!idle || idle == &wake_ready_mark) &&
           atomic_compare_exchange_strong(&wake_slot, &idle, &remote_replay_mark);
}

bool direct_turn_offer_remote_voice(void)
{
    if (!direct_app_ai_active() || direct_voice_wake_in_progress()) return false;
    uint8_t *ready = &wake_ready_mark;
    return atomic_compare_exchange_strong(&wake_slot, &ready, &remote_voice_mark);
}

bool direct_turn_begin_remote_capture(void)
{
    if (!direct_app_ai_active() || direct_voice_wake_in_progress()) return false;
    uint8_t *ready = &wake_ready_mark;
    if (!atomic_compare_exchange_strong(&wake_slot, &ready, &remote_capture_mark)) return false;
    /* Like USB, do not interrupt a local wake accepted while reserving. */
    if (direct_voice_wake_in_progress() || !direct_app_ai_active()) {
        (void)direct_turn_end_remote_capture(NULL);
        return false;
    }
    return direct_turn_remote_capture_active();
}

bool direct_turn_remote_capture_active(void)
{
    return atomic_load(&wake_slot) == &remote_capture_mark;
}

/* The LCD reads this after checking capture: the slot moves directly from
 * capture to an owned WAV to wav_busy_mark, including encoding and upload. */
bool direct_turn_wav_pending(void)
{
    uint8_t *entry = atomic_load(&wake_slot);
    return entry && entry != &wake_ready_mark && entry != &wake_busy_mark &&
           entry != &remote_capture_mark && entry != &remote_voice_mark && entry != &remote_replay_mark;
}

bool direct_turn_end_remote_capture(uint8_t *wav)
{
    uint8_t *reserved = &remote_capture_mark;
    const bool active = direct_app_ai_active();
    if (wav && !active) return false;
    return atomic_compare_exchange_strong(&wake_slot, &reserved,
                                         wav ? wav : active ? &wake_ready_mark : NULL);
}

bool direct_turn_offer_wake_wav(uint8_t *wav)
{
    uint8_t *ready=&wake_ready_mark;
    return wav && atomic_compare_exchange_strong(&wake_slot,&ready,wav);
}

bool direct_turn_wake_audio_available(void)
{
    return atomic_load(&wake_slot)==&wake_ready_mark;
}

bool direct_turn_wake_audio_busy(void)
{
    uint8_t *entry=atomic_load(&wake_slot);
    return entry && entry!=&wake_ready_mark;
}

static void free_recording(uint8_t *recording)
{
    if(!recording || recording==&wav_busy_mark || recording==&wake_ready_mark || recording==&wake_busy_mark ||
       recording==&remote_voice_mark || recording==&remote_capture_mark || recording==&remote_replay_mark) return;
    volatile uint8_t *p=recording;
    for(size_t i=0;i<DUCK_ASR_WAV_SIZE;i++) p[i]=0;
    free(recording);
}

static bool claim_usb(void)
{
    uint8_t *entry=atomic_load(&wake_slot);
    if((entry && entry!=&wake_ready_mark) || direct_voice_wake_in_progress() ||
       !atomic_compare_exchange_strong(&wake_slot,&entry,&wake_busy_mark)) return false;
    /* The mic task can publish a wake while we are claiming the idle slot. */
    if(direct_voice_wake_in_progress()) {
        atomic_store(&wake_slot,entry);
        return false;
    }
    return true;
}

void direct_turn_init(const char *edu_token)
{
    edu=edu_token;
}
bool direct_turn_failed(void) { return last_failure; }
void direct_turn_dismiss_failure(void) { last_failure = false; }

static void report_failure(const char *stage, int http, bool model_request)
{
    const char *why;
    switch (http) {
    case 401: why = model_request ? "device authorization rejected; check firmware and service compatibility" : "user access token invalid or expired"; break;
    case 403: why = model_request ? "device not authorized; check pairing or billing permissions" : "permission, quota or billing admission denied"; break;
    case 404: why = "endpoint unavailable; check deployment"; break;
    case 409: why = "operation already exists or idempotency conflict"; break;
    case 429: why = "rate limited"; break;
    case 503: why = model_request ? "device authorization or model service temporarily unavailable" : "service not configured, busy or unavailable"; break;
    default: why = "service, input, connection or local processing failed"; break;
    }
    printf("duck.error: %s: %s (HTTP %d); not retried\n", stage, why, http);
    phase = IDLE; wake_turn=false; last_failure = true;
}

static void fail(const char *stage, int http) { report_failure(stage,http,false); }

static void print_text(const char *tag, const char *s, size_t n)
{
    fputs(tag,stdout);
    for(size_t i=0;i<n;i++) {
        const unsigned c=(unsigned char)s[i];
        if(c=='\n') fputs("\\n",stdout);
        else if(c=='\t') fputs("\\t",stdout);
        else if(c=='\\') fputs("\\\\",stdout);
        else if(c<32 || c==127) printf("\\u%04x",c);
        else if(c==0xc2 && i+1<n && (unsigned char)s[i+1]>=0x80 && (unsigned char)s[i+1]<=0x9f) printf("\\u%04x",(unsigned char)s[++i]);
        else fputc((int)c,stdout);
    }
    fputs("\n",stdout); fflush(stdout);
}

static void submit(const char *text)
{
    if (!direct_app_ai_active() || duck_port_submit(text) != ESP_OK) { fail("Agent submit",0); return; }
    phase = THINKING; puts("duck.accepted");
}

static void speak(void)
{
    if (!direct_app_ai_active() || !last_reply[0] || direct_tts_begin(edu,last_reply)!=ESP_OK) {
        fail("TTS start",0); return;
    }
    phase = SPEAKING; puts("duck.tts: requested");
}

static void begin_talk(bool remote)
{
    if (!duck_port_voice_claim()) { fail("Voice turn busy", 0); return; }
    if (direct_asr_begin_voice() != ESP_OK) {
        duck_port_voice_finish(NULL);
        fail("Voice turn start", 0);
        return;
    }
    phase = VOICE_CAPTURE;
    wake_turn = remote;
    barge_offline = false;
    puts("duck.voice: recording one short utterance; speech-to-speech requested");
}

static void process_usb_line(const char *line, bool overflow, bool online)
{
    if (overflow || !line) { puts("duck.error: invalid USB line"); return; }
    const bool text = !strncmp(line,"chat ",5) && duck_port_text_valid(line+5,DUCK_USB_TEXT_MAX,false);
    const bool listen = !strcmp(line,"listen"), talk = !strcmp(line,"talk"), replay = !strcmp(line,"speak");
    if (!text && !listen && !talk && !replay) { puts("duck.error: use chat <text>, listen, talk or speak"); return; }
    if (phase!=IDLE || !online || !direct_app_ai_active()) {
        puts("duck.error: unavailable or busy; nothing queued"); return;
    }
    if ((listen || replay) && (!edu || !*edu)) { puts("duck.error: listen and speak need a separate edu-api user token"); return; }
    if (replay && !last_reply[0]) { puts("duck.error: no successful reply to speak"); return; }
    if (!claim_usb()) { puts("duck.error: unavailable or busy; nothing queued"); return; }
    last_failure = false;
    wake_turn=false;
    if (replay) { speak(); return; }
    last_reply[0] = 0;
    if (text) { submit(line+5); return; }
    if (talk) {
        begin_talk(false);
        return;
    }
    if (direct_asr_begin(edu)!=ESP_OK) { fail("ASR start",0); return; }
    phase = TRANSCRIBING;
    puts("duck.asr: recording one short utterance; upload for transcription requested");
}

static void publish_idle(bool online)
{
    if(phase!=IDLE) return;
    uint8_t *busy=atomic_load(&wake_slot);
    if(busy!=&wake_busy_mark && busy!=&wav_busy_mark) return;
    (void)atomic_compare_exchange_strong(&wake_slot,&busy,
        online && direct_app_ai_active() ? &wake_ready_mark : NULL);
}

void direct_turn_line(const char *line, bool overflow, bool online)
{
    process_usb_line(line,overflow,online);
    publish_idle(online);
}

static void consume_wake(bool online)
{
    uint8_t *entry=atomic_load(&wake_slot);
    if(!direct_app_ai_active() || (!online && entry!=&remote_replay_mark)) {
        if(atomic_compare_exchange_strong(&wake_slot,&entry,NULL)) free_recording(entry);
        return;
    }
    if(!entry || entry==&wake_busy_mark || entry==&wav_busy_mark) {
        (void)atomic_compare_exchange_strong(&wake_slot,&entry,&wake_ready_mark);
        return;
    }
    if(entry==&wake_ready_mark || entry==&remote_capture_mark) return;
    uint8_t *busy = (entry==&remote_replay_mark || entry==&remote_voice_mark) ? &wake_busy_mark : &wav_busy_mark;
    if(!atomic_compare_exchange_strong(&wake_slot,&entry,busy)) return;
    if(entry==&remote_replay_mark) {
        if(!direct_voice_wake_in_progress() && direct_tts_begin_reply_pcm(&last_pcm)==ESP_OK) {
            last_failure=false;
            phase=REPLY_PCM;
        }
        publish_idle(online);
        return;
    }
    if (entry == &remote_voice_mark) {
        if (!direct_voice_wake_in_progress()) {
            last_failure = false;
            last_reply[0] = 0;
            begin_talk(true);
        }
        publish_idle(online);
        return;
    }
    if(!duck_port_voice_claim()) {
        free_recording(entry);
        publish_idle(online);
        return;
    }
    if(direct_asr_begin_voice_wav(entry)!=ESP_OK) {
        free_recording(entry);
        duck_port_voice_finish(NULL);
        fail("Voice turn start",0);
        publish_idle(online);
        return;
    }
    last_failure=false;
    wake_turn=true;
    barge_offline=false;
    phase=VOICE_CAPTURE;
}

static void complete_reply(duck_voice_result_t *finished,bool stopped)
{
    if(finished) {
        /* The user stopped the speaker, not the already received reply. */
        if(!wake_turn) {
            print_text("duck.transcript: ",finished->text.user,finished->text.user_len);
            print_text("duck.reply: ",finished->text.assistant,finished->text.assistant_len);
            memcpy(last_reply,finished->text.assistant,finished->text.assistant_len+1);
        }
        if(!duck_port_voice_finish(&finished->text))puts("duck.warning: could not save conversation history");
        duck_voice_result_free(finished);
    }
    phase=IDLE; wake_turn=false; puts(stopped?"duck.tts: stopped":"duck.tts: finished");
}

static void advance_turn(bool online)
{
    if (phase==BARGE_CAPTURE) {
        if(!online || !direct_app_ai_active()) barge_offline=true;
        uint8_t *next=NULL;
        if(!direct_voice_poll_barge_wav(&next)) return;
        /* Keep the conversation slot; the interrupted reply is not stored.
         * Only upload one complete local capture, and never retry it. */
        if(!barge_offline && next && direct_asr_begin_voice_wav(next)==ESP_OK) {
            wake_turn=true; /* Ambient voice, not a USB-initiated recording. */
            phase=VOICE_CAPTURE;
            return;
        }
        free_recording(next);
        duck_port_voice_finish(NULL);
        if(barge_offline) { phase=IDLE; wake_turn=false; }
        else report_failure("Interrupted voice capture",0,true);
    } else if (phase==TRANSCRIBING) {
        char transcript[DUCK_USB_TEXT_MAX+1] = {0}; int http = 0;
        if (!direct_asr_poll(transcript,sizeof(transcript),&http)) return;
        if (http!=200 || !online || !duck_port_text_valid(transcript,DUCK_USB_TEXT_MAX,false)) fail("ASR",http);
        else submit(transcript); /* One recognized utterance -> one board Agent turn. */
        memset(transcript,0,sizeof(transcript));
    } else if (phase==THINKING) {
        char *answer=duck_port_take_reply();
        if (!answer) return;
        int http=duck_port_last_status();
        if (!direct_app_ai_active() || http!=200 || !strcmp(answer,"Sorry, I encountered an error.") ||
            !duck_port_text_valid(answer,DUCK_REPLY_MAX,true)) report_failure("Responses",http,true);
        else {
            memcpy(last_reply,answer,strlen(answer)+1);
            print_text("duck.reply: ",last_reply,strlen(last_reply));
            phase=IDLE;
        }
        free(answer);
    } else if (phase==VOICE_CAPTURE) {
        int http=0;
        const bool active=online && direct_app_ai_active();
        if(!active) barge_offline=true;
        /* Poll before offline cancellation: DONE already owns a complete
         * reply and no longer requires the network. */
        duck_voice_result_t *finished=NULL;
        bool interrupted=false;
        if(!direct_asr_poll_voice(&finished,&http,&interrupted)) {
            if(!direct_app_ai_active()) direct_asr_cancel();
            else if(!online) direct_asr_cancel_pending_voice();
            return;
        }
        if(interrupted) {
            duck_voice_result_free(finished);
            phase=BARGE_CAPTURE;
            puts("duck.voice: reply interrupted; recording one short utterance");
            return;
        }
        const bool streamed=finished && finished->playout!=DUCK_BUFFERED;
        if(!direct_app_ai_active() || http!=200 || !finished || (!streamed && !finished->clip.data) ||
           (!!finished->clip.data != !!finished->clip.bytes) || finished->clip.bytes>DUCK_VOICE_PCM_MAX || (finished->clip.bytes&1u)) {
            duck_voice_result_free(finished);
            duck_port_voice_finish(NULL);
            report_failure("Voice turn",http,true); return;
        }
        duck_voice_clip_clear(&last_pcm);
        last_pcm=finished->clip;
        finished->clip=(duck_voice_clip_t){0};
        atomic_store(&replay_available,last_pcm.data!=NULL);
        if(streamed) {
            complete_reply(finished,finished->playout==DUCK_STREAM_STOPPED);
            return;
        }
        if(direct_tts_begin_reply_pcm(&last_pcm)!=ESP_OK) {
            duck_voice_result_free(finished);
            duck_port_voice_finish(NULL);
            report_failure("Voice playback",http,true); return;
        }
        pending_reply=finished;
        phase=REPLY_PCM;
    } else if(phase==REPLY_PCM) {
        esp_err_t result=ESP_FAIL;
        bool stopped=false;
        if(!direct_tts_poll_reply_pcm(&result,&stopped)) return;
        duck_voice_result_t *finished=pending_reply;
        pending_reply=NULL;
        if(result!=ESP_OK || !direct_app_ai_active()) {
            if(finished) duck_port_voice_finish(NULL);
            duck_voice_result_free(finished);
            fail("Voice playback",0); return;
        }
        complete_reply(finished,stopped);
    } else if (phase==SPEAKING) {
        esp_err_t result=ESP_FAIL; int http=0;
        if (!direct_tts_poll(&result,&http)) return;
        if (result!=ESP_OK || http!=200) { fail("TTS",http); return; }
        phase=IDLE; wake_turn=false; puts("duck.tts: finished");
    }
}

void direct_turn_tick(bool online)
{
    direct_voice_barge_online(online);
    if(phase==IDLE) consume_wake(online);
    else {
        advance_turn(online);
        publish_idle(online);
    }
}
