/*
 * The Worlds tracer, built into gawk.
 * The Dockerfile copies every file in this folder into gawk's source and builds them in.
 * The tracer is active when the environment variable WORLDS_FD names an open file
 * descriptor on the calls pipe. Without it, gawk runs as it always does.
 */
#ifndef WORLDS_H
#define WORLDS_H

#include "awk.h"

/* A string-to-string table that remembers the last value sent for each variable. */
struct worlds_map {
	struct worlds_entry **slots;
	size_t size;
	size_t count;
	unsigned long pass;	/* counts the checks, to find the entries a check didn't see */
};

/* One awk function call, or the rule at the bottom of the stack. */
struct worlds_frame {
	NODE *func;		/* NULL for a rule */
	int rule;		/* BEGIN, Rule or END, for a rule */
	bool main;		/* the code is in main.awk */
	long line;		/* the line of main.awk that is running in this frame, or 0 */
	NODE **locals;		/* the function's parameters and locals */
	INSTRUCTION *prev;	/* the instruction that ran last in this frame */
	bool again;		/* a jump came back to an instruction of this run of the line */
	INSTRUCTION *ran[64];	/* the instructions of this run of the line, in order */
	int nran;
	struct worlds_map vars;	/* the locals' last values */
};

extern int worlds_fd;			/* the calls pipe, or -1 */
extern struct worlds_frame *worlds_frames;	/* worlds_frames[0] is the rule */
extern int worlds_depth;		/* index of the innermost frame */

/* Sends one event. lens may be NULL when every field ends with a NUL. */
void worlds_send(const char *name, int count, const char **fields, const size_t *lens);
/* Writes the buffered events to the pipe. */
void worlds_flush(void);
/* The innermost frame in main.awk, or NULL. */
struct worlds_frame *worlds_main_frame(void);
/* Sends what the innermost frame in main.awk has changed since it was last checked. */
void worlds_send_changes(void);

/*
 * The features in the other files of this folder define these.
 * The tracer has empty versions of them, so each feature can be left out.
 */
/* Called once, before the program's first instruction. */
void worlds_stdout_start(void);
/* Sends what the program has printed since the last call. */
void worlds_stdout_drain(void);
/* Called when the caller asks the program to stop, before it ends. */
void worlds_stopping(void);

#endif
