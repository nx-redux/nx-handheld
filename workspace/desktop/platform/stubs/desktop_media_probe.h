// Desktop build of the Media Player: a video file's duration, read from its container
// header without a decoder (the device's ffplay gets it from libavformat). Plain C, no
// SDL. Used by desktop_ffplay.c for the OSD's "0:12 / 3:45" and progress bar and for
// -autoexit at the end.
//   MP4 / MOV / M4V / 3GP: moov > mvhd (version 0 and 1, 64-bit box sizes)
//   Matroska / WebM:       Segment > Info > TimecodeScale + Duration (float or double)
//   AVI:                   RIFF > hdrl > avih (microseconds per frame x total frames)
// Anything else (TS, FLV, WMV, MPG, a damaged file) is unknown: the OSD then shows the
// running time alone, as ffplay does for a container that reports no duration.
#ifndef DESKTOP_MEDIA_PROBE_H
#define DESKTOP_MEDIA_PROBE_H

// Longest duration believed (about 115 days); anything longer, +inf or NaN is unknown.
#define DESKTOP_MEDIA_MAX_DURATION 1e7

// Duration in seconds (0 < d <= DESKTOP_MEDIA_MAX_DURATION), or 0 when unknown.
double DesktopMedia_probeDuration(const char* path);

#endif
