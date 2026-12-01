#ifndef PROFILE_REPORT_H
#define PROFILE_REPORT_H

/* The profiler's frames (kek_profile.h) averaged and printed: the whole run,
   and windows of PROFILE_REPORT_WINDOW frames one after another, so a run
   that walked from one place to another shows both. For the headless
   runner's --profile and the DOS layer's PROFILE.TXT; the frames are
   whatever the engine was built to count, zeros without KEK_PROFILE.

   Not part of kek: a copy of it goes with the rest of platform/. */

#include <stdio.h>
#include <kek.h>

#define PROFILE_REPORT_WINDOW 32u
/* Windows kept for the table; a run longer than this many keeps its total
   but tabulates only its first. 64 windows of 32 frames is a minute at 30
   fps, three at 10. */
#define PROFILE_REPORT_WINDOWS 64u

typedef struct ProfileReport {
    KEK_ProfileFrame total;
    unsigned long frames;
    KEK_ProfileFrame window;
    unsigned window_frames;
    KEK_ProfileFrame windows[PROFILE_REPORT_WINDOWS];
    unsigned windows_count;
} ProfileReport;

void profile_report_init(ProfileReport* r);
/* One frame more, as kek_profile_frame gives it. */
void profile_report_add(ProfileReport* r, const KEK_ProfileFrame* frame);
/* A frame on average over the run, what its counters mean, and the table of
   windows. note is a line said first, say which clock timed it. */
void profile_report_print(const ProfileReport* r, FILE* out, const char* note);

#endif // PROFILE_REPORT_H
