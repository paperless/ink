/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * ai.h -- translation and Explain through Claude (Messages API) or OpenAI (Responses API), using
 * the reader's own key (ink/anthropic-key.txt, ink/openai-key.txt). C has no official SDK, so this is raw HTTP. The request
 * goes through net.c, which checks the certificate and the name first. It's never on a command line. BusyBox wget can't verify anything.
 */
#ifndef AI_H
#define AI_H
#include <stddef.h>

#define AI_DEFAULT_MODEL "claude-haiku-5-5"
#define AI_DEFAULT_MODEL_OPENAI "gpt-6-luna"

/* The choice in Settings. These lists are what a person picks from: current models only, cheapest
 * first, with the name each company uses. A saved model no longer listed falls back to the default. */
enum { AI_CLAUDE = 0, AI_OPENAI, AI_NPROVIDERS };
#define AI_MODELS_PER 4
typedef struct { const char *id, *name, *note; } AiModel;
const char    *ai_provider_name(int provider);      /* "Claude", "OpenAI" */
const char    *ai_key_filename(int provider);       /* in ink/ */
const AiModel *ai_models(int provider);             /* AI_MODELS_PER of them */
const AiModel *ai_model_find(int provider, const char *id);     /* falls back to the default */
typedef struct { int provider; char model[AI_NPROVIDERS][64]; char effort[AI_NPROVIDERS][8]; } AiSettings;
/* "" is Auto: high for the first (cheapest) model of each list, which needs the help, medium for the rest. */
const char *ai_effort_auto(int provider, const char *model);
const char *ai_effort_for(const AiSettings *s, int provider);
/* Auto, low, medium, high, Auto... */
void ai_effort_next(AiSettings *s, int provider);
void ai_settings_load(const char *home, AiSettings *s);
void ai_settings_save(const char *home, const AiSettings *s);
/* The provider in use: the chosen one, or the other when only the other has a key. -1 with no keys. */
int  ai_effective(const AiSettings *s, const char *pubdir);
int  ai_has_key(int provider, const char *keydir);
/* A key file the owner put on storage, moved to keydir and wiped from storage. 1 if moved, 0 if there's none to move, -1 if
 * it couldn't be stored, in which case the file stays. */
int  ai_key_absorb(int provider, const char *pubdir, const char *keydir);
void ai_key_remove(int provider, const char *keydir);
enum { AI_OK = 0, AI_ERR_ARGS = 2, AI_ERR_AUTH = 10, AI_ERR_BILLING = 11, AI_ERR_BUSY = 12,
       AI_ERR_OTHER = 13, AI_ERR_NET = 14, AI_ERR_REFUSED = 15 };

/* What a request is for. Translation is the default. Book text never goes out with its title, so
 * the model has less to recognise and spoil. */
enum { AI_TASK_TRANSLATE = 0, AI_TASK_LEARN, AI_TASK_RECAP, AI_TASK_DIGEST, AI_TASK_FIXLIB };
void ai_set_task(int task, const char *lang);
int  ai_task_from_name(const char *name);       /* -1 if unknown */
/* The most a request may send: about 6,000 tokens, which catches a bug. A recap is the exception: it
 * sends the book so far, which the reader sees an estimate of and agrees to first. Its limit keeps it
 * inside what the models accept (about 1M tokens) and what this device can hold. */
#define AI_MAX_INPUT_BYTES 24000
#define AI_MAX_RECAP_BYTES 1500000

/* Pure, and host tested. All return malloc'd text, or 0. */
char *ai_json_escape(const char *s);
char *ai_build_body_openai(const char *model, const char *effort, const char *lang, const char *before, const char *page, const char *after);
char *ai_response_text_openai(const char *json, int *refused);
/* Which error a failure is. A 429 can mean rate limit or no credit, and only the body says which. */
int   ai_error_from(int status, const char *body);
/* 1 if a translation is mostly the source copied out. Low effort on a cheap model can do this. */
int   ai_is_echo(const char *source, const char *translated);
void  ai_usage_text(const char *json, char *o, size_t n);
char *ai_build_body(const char *model, const char *effort, const char *lang, const char *before, const char *page, const char *after);
/* Body from a raw HTTP response, with chunked encoding undone. *status gets the code. */
char *ai_http_body(const char *raw, size_t n, int *status);
/* Concatenated text blocks of a Messages response; thinking blocks are skipped. */
char *ai_response_text(const char *json, int *refused);
int   ai_status_to_err(int status);
char *ai_merge_blocks(const char *blocks, const char *translated);

/* Worker: `ink translate <in> <out> <lang>`. <in> is before \x1e passage \x1e after. */
int ai_translate_main(int provider, const char *model, const char *effort, const char *keyfile, const char *cafile, const char *in, const char *out, const char *lang);
/* 1 and the key if the file holds one; model too, from an optional model= line. */
int ai_read_key(const char *path, char *key, size_t kn, char *model, size_t mn);
/* Rough tokens for text: ascii and multi-byte counts are bytes. */
long ai_tokens_estimate(long ascii_bytes, long multi_bytes, int openai);

#endif
