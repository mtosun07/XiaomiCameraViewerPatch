/* Stands in for the five FFmpeg libraries of the app, all with the same content. The "video" is a file with the name of its
 * codec at byte 24. What is counted belongs to the library whose function was called. */
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define API __declspec(dllexport)

typedef struct { int index, id; void *codec, *priv; int num, den; long long start, duration; char more[136]; int *parameters; } Stream;
typedef struct { void *cls, *in, *out, *priv, *io; int flags; unsigned count; Stream **streams; } Format;
typedef struct Entry { char key[32], value[64]; struct Entry *next; } Entry;
static Stream stream; static Stream *streams[1] = { &stream }; static int parameters[2];
static char reader_mp4, a_codec;
static const struct { int id; const char *name; } codecs[] = { { 27, "h264" }, { 173, "hevc" }, { 12, "mpeg4" }, { 226, "av1" }, { 0, "h26" } };

API int fake_opened, fake_decoders, fake_options;          /* files, decoders and lists of options that were made */
API char fake_reader[16], fake_formats[64], fake_codecs[64];

API unsigned avformat_version(void) { return 58u << 16; }
API void *av_find_input_format(const char *name) { return strcmp(name, "mp4") ? NULL : &reader_mp4; }
API int av_dict_set(void **d, const char *key, const char *value, int flags) { Entry *e = (Entry *)calloc(1, sizeof *e); (void)flags; strcpy(e->key, key); strcpy(e->value, value); e->next = (Entry *)*d; *d = e; fake_options++; return 0; }
API void av_dict_free(void **d) { Entry *e = (Entry *)*d; while (e) { Entry *next = e->next; free(e); fake_options--; e = next; } *d = NULL; }
API int avformat_open_input(Format **f, const char *path, void *reader, void **options)
{
    char name[17] = ""; FILE *file = fopen(path, "rb"); Entry *e; int i;
    fake_opened++; strcpy(fake_reader, reader ? reader == av_find_input_format("mp4") ? "mp4" : "other" : "any"); fake_formats[0] = fake_codecs[0] = 0;
    for (e = options ? (Entry *)*options : NULL; e; e = e->next) strcpy(!strcmp(e->key, "format_whitelist") ? fake_formats : fake_codecs, e->value);
    if (!file) return -2;
    fseek(file, 24, SEEK_SET); i = (int)fread(name, 1, 16, file); fclose(file); name[i < 0 ? 0 : i] = 0;
    if (!strcmp(name, "broken")) return -1;
    *f = (Format *)calloc(1, sizeof **f); (*f)->streams = streams; (*f)->count = strcmp(name, "none") != 0;
    stream.num = 1; stream.den = 1000; stream.duration = 60000; stream.parameters = parameters; parameters[1] = -1;
    for (i = 0; i < (int)(sizeof codecs / sizeof *codecs); i++) if (!strcmp(codecs[i].name, name)) parameters[1] = codecs[i].id;
    return 0;
}
API int avformat_find_stream_info(Format *f, void **o) { (void)f; (void)o; return 0; }
API int av_find_best_stream(Format *f, int type, int wanted, int related, void **decoder, int flags) { (void)related; (void)flags; if (!f->count || type || wanted > 0) return -1; if (decoder) *decoder = &a_codec; return 0; }
API const char *avcodec_get_name(int id) { int i; for (i = 0; i < (int)(sizeof codecs / sizeof *codecs); i++) if (codecs[i].id == id) return codecs[i].name; return "unknown_codec"; }
API void avformat_close_input(Format **f) { free(*f); *f = NULL; }
API int av_read_frame(void *f, void *p) { (void)f; (void)p; return -1; }
API int av_seek_frame(void *f, int s, long long t, int how) { (void)f; (void)s; (void)t; (void)how; return 0; }
API void *avcodec_alloc_context3(void *codec) { (void)codec; return calloc(1, 16); }
API int avcodec_parameters_to_context(void *c, void *p) { (void)c; (void)p; return 0; }
API int avcodec_open2(void *c, void *codec, void **o) { (void)c; (void)codec; (void)o; fake_decoders++; return 0; }
API int avcodec_send_packet(void *c, void *p) { (void)c; (void)p; return 0; }
API int avcodec_receive_frame(void *c, void *f) { (void)c; (void)f; return -1; }
API void avcodec_flush_buffers(void *c) { (void)c; }
API void avcodec_free_context(void **c) { free(*c); *c = NULL; }
API void *av_packet_alloc(void) { return calloc(1, 128); }
API void av_packet_unref(void *p) { (void)p; }
API void av_packet_free(void **p) { free(*p); *p = NULL; }
API void *av_frame_alloc(void) { return calloc(1, 512); }
API void av_frame_free(void **p) { free(*p); *p = NULL; }
API int av_opt_set_int(void *o, const char *name, long long v, int flags) { (void)o; (void)name; (void)v; (void)flags; return 0; }
API void *sws_getCachedContext(void *c, int a, int b, int d, int e, int f, int g, int h, void *i, void *j, void *k) { (void)a; (void)b; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; (void)j; (void)k; return c; }
API int sws_scale(void *c, void *a, void *b, int d, int e, void *f, void *g) { (void)c; (void)a; (void)b; (void)d; (void)e; (void)f; (void)g; return 0; }
API void sws_freeContext(void *c) { (void)c; }
