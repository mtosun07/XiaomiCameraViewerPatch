/* Downloads recordings from the SD cards of the cameras.
 *
 * The module sits between the app and libmiss.dll on the file channel (RDT). It
 * keeps the lists of recordings that the app asks for, and sends its own file
 * requests while the channel is free. All functions can be called from any thread.
 */
#ifndef DOWNLOAD_H
#define DOWNLOAD_H
#include <windows.h>
#ifdef __cplusplus
extern "C" {
#endif

#define DL_ID_LEN 64
#define DL_NAME_LEN 128

typedef int (__cdecl *dl_send_fn)(void *session, const void *data, unsigned len);

typedef enum {
    DL_QUEUED,                  /* also while the camera is not connected */
    DL_ACTIVE,
    DL_DONE,
    DL_SKIPPED,                 /* the target file was already there */
    DL_CANCELLED,
    DL_FAILED
} dl_state;

typedef enum {
    DL_OK,
    DL_E_NO_REPLY,              /* the camera did not answer */
    DL_E_REFUSED,               /* the answer was not a video, e.g. the clip was overwritten */
    DL_E_INCOMPLETE,            /* the transfer stopped before the end */
    DL_E_TOO_LARGE,
    DL_E_TOO_SLOW,              /* it was not complete after a time that is enough for every camera */
    DL_E_DAMAGED,               /* all of it came, but it ends inside one of its parts: the camera has no more of it.
                                 * With DL_DONE and DL_SKIPPED: that is what the file has, see dl_add */
    DL_E_DISK                   /* os_error has the Windows error code */
} dl_error;

typedef struct { DWORD start; DWORD seconds; } dl_clip;     /* start: Unix time, UTC */
typedef struct { char did[DL_ID_LEN], model[DL_ID_LEN]; WCHAR name[DL_NAME_LEN]; int connected, listed, stuck; unsigned clips, list; } dl_camera;
                                /* listed: the list is from this connection; list: another number for every changed list
                                 * stuck: a request was never answered, so nothing more is asked for on this connection, see dl_received() */
typedef struct {
    unsigned id;
    char     did[DL_ID_LEN];
    dl_clip  clip;
    dl_state state;
    dl_error error;
    DWORD    os_error;
    DWORD    received, size;    /* bytes; size is 0 while unknown */
    int      first;             /* 1 goes before the others of the camera, 2 before those and is a preview */
    int      keep;              /* also what is damaged is saved */
} dl_job;

/* At the end of the name of a file that was saved although it is damaged, before ".mp4". */
#define DL_DAMAGED L"-damaged"

/* For the module that is loaded in place of libmiss.dll. */
int  dl_start(dl_send_fn send);
void dl_opened(void *session, const char *did, const char *model, const WCHAR *name);   /* name can be NULL */
void dl_disconnected(void *session);
unsigned dl_closing(void *session);                         /* before the real close; waits for a running send. What still comes of a file is kept from the app. 0: not known, or being closed already */
void dl_closed(void *session, unsigned closing);            /* after the real close, with what dl_closing gave */
int  dl_app_send(void *session, const void *data, unsigned len);
/* 1: keep it from the app. A reply does not say which recording it is. So after a request that was not answered, nothing is
 * asked for until its reply has come after all, or there is a new connection. */
int  dl_received(void *session, const void *data, unsigned len);

/* For the window. The list functions return the total count, which can exceed max. */
unsigned dl_cameras(dl_camera *out, unsigned max);
unsigned dl_clips(const char *did, dl_clip *out, unsigned max);     /* oldest first */
unsigned dl_jobs(dl_job *out, unsigned max);
/* Returns the ID of the job, or 0. With keep, a recording that is damaged on the card is saved as it is, and DL_DAMAGED is
 * added to the name. One that turns out to be whole gets the path as it is given. A transfer that stopped early fails all the same. */
unsigned dl_add(const char *did, dl_clip clip, const WCHAR *path, int first, int keep);
int      dl_move(unsigned id, const WCHAR *path);                   /* another target for a job. 0: it is over, and what it saved is where it was */
int      dl_paused(void);                                           /* 1: the disk is full, or would be with less than 100 MB left, 2: its drive is gone; goes on by itself */
void     dl_cancel(unsigned id);                                    /* 0: all jobs */
void     dl_forget(const char *did, DWORD start, unsigned before);  /* drops what is done up to that clip, with a smaller ID, and with it what failed before for the same clips */
LONG     dl_version(void);                                          /* changes when any of the above changes */

/* There is nothing to be gained from asking again. */
static __inline int dl_hopeless(dl_error e) { return e == DL_E_REFUSED || e == DL_E_TOO_LARGE || e == DL_E_DAMAGED; }

/* What was written is on the disk afterwards. Drives that do not know the call are taken as they are. */
static __inline DWORD dl_flush(HANDLE f)
{
    DWORD e = FlushFileBuffers(f) ? 0 : GetLastError();
    return e == ERROR_INVALID_FUNCTION || e == ERROR_NOT_SUPPORTED ? 0 : e;
}

#ifdef __cplusplus
}
#endif
#endif
