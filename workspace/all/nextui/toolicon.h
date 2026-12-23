#ifndef TOOLICON_H
#define TOOLICON_H
#include <stdbool.h>
// A tool pak's own icon: <pak>/icon.png as an absolute path (a MenuArt file), or NULL when pak_path isn't a .pak folder,
// or has no icon.png or one whose header can't be read or is over IMAGE_PROBE_MAX_SIDE. Looked up once per pak, until
// ToolIcon_forget (a new menu generation: a rescan or a tab switch). The string is only good until the next call.
const char* ToolIcon_fileFor(const char* pak_path);
void ToolIcon_forget(void);
// path is one ToolIcon_fileFor gives (a .pak folder's icon.png), by its name alone. Safe on any thread.
bool ToolIcon_isIcon(const char* path);
#endif
