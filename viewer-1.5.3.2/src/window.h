/* The menu entries and the Turkish texts of the app. */
#ifndef WINDOW_H
#define WINDOW_H
#include <windows.h>
#ifdef __cplusplus
extern "C" {
#endif
void window_register(HINSTANCE self);       /* from DllMain; the rest starts together with the app's QApplication */
/* did and name point to QString objects of the app. Returns 0 if did is not the expected one. */
int  window_read_name(const void *did, const void *name, const char *expected_did, WCHAR *out, unsigned size);
#ifdef __cplusplus
}
#endif
#endif
