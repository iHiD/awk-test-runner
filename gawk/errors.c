/*
 * Sends gawk's errors on the calls pipe as @error_raised, with @error_frame_added
 * for each frame in main.awk. structured-errors.patch calls worlds_error() from
 * gawk's err(), after gawk has printed the message.
 *
 * While gawk parses the program, a syntax error is two messages: the line of code,
 * then a caret under the place where parsing failed, followed by the reason.
 * Any other error then is a compile error, and an error while the program runs is a runtime error.
 */
#include "worlds.h"

static char *code_line;		/* the line of code that gawk printed before the caret */

static bool in_main(const char *file)
{
	if (file == NULL)
		return false;
	const char *base = strrchr(file, '/');
	return strcmp(base != NULL ? base + 1 : file, "main.awk") == 0;
}

static const char *base_name(const char *file)
{
	const char *base = strrchr(file, '/');
	return base != NULL ? base + 1 : file;
}

/* Sends one frame for each call in main.awk that is running, the innermost first. */
static void send_frames(long innermost_line)
{
	bool first = true;
	for (int i = worlds_depth; i >= 0; i--) {
		struct worlds_frame *f = &worlds_frames[i];
		if (! f->main)
			continue;
		char ln[32];
		snprintf(ln, sizeof ln, "%ld", first && innermost_line > 0 ? innermost_line : f->line);
		const char *function = f->func != NULL ? f->func->vname : ruletab[f->rule];
		const char *fields[3] = { ln, "main.awk", function };
		worlds_send("@error_frame_added", 3, fields, NULL);
		first = false;
	}
}

static void send_error(const char *kind, long line, const char *message, int extra, const char **pairs)
{
	char ln[32] = "";
	if (line > 0)
		snprintf(ln, sizeof ln, "%ld", line);
	const char *fields[16] = { kind, ln, "", message };
	for (int i = 0; i < extra && i < 12; i++)
		fields[4 + i] = pairs[i];
	worlds_send("@error_raised", 4 + extra, fields, NULL);
}

static void syntax_error(const char *caret_line)
{
	/* gawk keeps tabs and puts a space for every other character before the caret */
	const char *caret = strchr(caret_line, '^');
	char column[32];
	snprintf(column, sizeof column, "%ld", (long) (caret - caret_line) + 1);
	const char *message = caret[1] == ' ' ? caret + 2 : caret + 1;

	size_t size = (code_line ? strlen(code_line) : 0) + strlen(caret_line) + 2;
	char *raw = malloc(size);
	snprintf(raw, size, "%s\n%s", code_line ? code_line : "", caret_line);

	/*
	 * When parsing stops at the end of a line, gawk has already counted the new line,
	 * and the code it prints is the line before. The error belongs to the code it prints.
	 */
	long line = in_main(source) ? sourceline : 0;
	if (line > 1 && strcmp(message, "unexpected newline or end of string") == 0)
		line--;
	/* at the end of the file there is no code to point at */
	bool at_end = code_line != NULL && strcmp(code_line, "(END OF FILE)") == 0;
	const char *pairs[6] = { "file", source != NULL ? base_name(source) : "", "raw", raw, "start_column", column };
	send_error("syntax", line, message, at_end ? 4 : 6, pairs);
	free(raw);
}

void worlds_error(bool isfatal, const char *s, const char *emsg, va_list argp)
{
	if (worlds_fd < 0)
		return;
	char message[4096];
	vsnprintf(message, sizeof message, emsg, argp);
	bool running = worlds_frames != NULL;

	if (! running && *s == '\0') {
		const char *p = message;
		while (*p == ' ' || *p == '\t')
			p++;
		if (*p == '^') {
			syntax_error(message);
			worlds_flush();
		} else {
			free(code_line);
			code_line = strdup(message);
		}
		return;
	}
	if (! isfatal && strncmp(s, "error", 5) != 0)
		return;	/* a warning */

	if (! running) {
		const char *pairs[2] = { "file", source != NULL ? base_name(source) : "" };
		send_error("compile", in_main(source) ? sourceline : 0, message, source != NULL ? 2 : 0, pairs);
		worlds_flush();
		return;
	}

	if (! isfatal)
		return;	/* gawk carries on */

	/* what the program printed and changed before the error comes first */
	worlds_stdout_drain();
	worlds_send_changes();
	struct worlds_frame *f = worlds_main_frame();
	long line = in_main(source) && sourceline > 0 ? sourceline : (f != NULL ? f->line : 0);
	send_error("runtime", line, message, 0, NULL);
	send_frames(line);
	worlds_flush();
}

/* The caller has asked the program to stop because it ran for too long. */
void worlds_stopping(void)
{
	struct worlds_frame *f = worlds_main_frame();
	long line = f != NULL ? f->line : 0;
	send_error("timeout", line, "", 0, NULL);
	send_frames(line);
}
