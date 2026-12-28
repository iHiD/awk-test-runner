/*
 * Sends what the program prints as @stdout_written, with the line of main.awk that printed it.
 *
 * Once the program starts, fd 1 points at an unlinked temporary file opened with O_APPEND,
 * so it catches every write to stdout, including those of commands run by system().
 * The tracer calls worlds_stdout_drain() before each new line, call and return, so what the
 * file holds then belongs to the line that was running. The text is also copied to the real
 * stdout, where the engine finds it and cuts it out.
 */
#include "worlds.h"
#include <fcntl.h>

static int real_stdout = -1;
static int captured = -1;
static bool wrote;	/* the program may have written since the last drain */

void worlds_stdout_drain(void)
{
	if (captured < 0 || ! wrote)
		return;
	wrote = false;
	(void) flush_io();
	off_t size = lseek(captured, 0, SEEK_END);
	if (size <= 0)
		return;
	char *text = malloc(size);
	ssize_t got = pread(captured, text, size, 0);
	if (got > 0) {
		struct worlds_frame *f = worlds_main_frame();
		char ln[32] = "";
		if (f != NULL && f->line > 0)
			snprintf(ln, sizeof ln, "%ld", f->line);
		const char *fields[2] = { ln, text };
		size_t lens[2] = { strlen(ln), (size_t) got };
		worlds_send("@stdout_written", 2, fields, lens);
		for (ssize_t done = 0, n; done < got; done += n)
			if ((n = write(real_stdout, text + done, got - done)) <= 0)
				break;
	}
	free(text);
	/* with O_APPEND, the next write starts at the beginning again */
	(void) ftruncate(captured, 0);
}

/* Output from a command started with print | "cmd" can arrive at any time, up to its close at the end. */
static void drain_at_exit(void)
{
	wrote = true;
	worlds_stdout_drain();
}

void worlds_stdout_start(void)
{
	char path[] = "/tmp/worlds-stdout-XXXXXX";
	int fd = mkstemp(path);
	if (fd < 0)
		return;
	close(fd);
	fd = open(path, O_RDWR | O_APPEND);
	unlink(path);
	if (fd < 0)
		return;
	fflush(stdout);
	real_stdout = dup(1);
	dup2(fd, 1);
	captured = fd;
	atexit(drain_at_exit);
}

/* Notes each instruction that can write to stdout, so a drain after any other line costs nothing. */
static int note_writes(INSTRUCTION **pi)
{
	switch ((*pi)->opcode) {
	case Op_K_print:
	case Op_K_print_rec:
	case Op_K_printf:
	case Op_builtin:
		wrote = true;
		break;
	default:
		break;
	}
	return true;
}

__attribute__((constructor)) static void worlds_stdout_init(void)
{
	const char *fd = getenv("WORLDS_FD");
	if (fd != NULL && *fd != '\0' && fcntl(atoi(fd), F_GETFD) >= 0)
		register_exec_hook(note_writes, NULL);
}
