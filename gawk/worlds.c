/*
 * The Worlds line tracer, built into gawk.
 *
 * gawk calls worlds_pre() before every instruction it runs. For code in main.awk,
 * it sends @line_started when a new line starts, and @variable_changed for each
 * variable that the line before it changed, as "The pipe" in the Worlds design describes.
 * Events wait in a buffer, which goes to the pipe before each call out of main.awk,
 * so they reach the engine before the world call that follows them.
 */
#include "worlds.h"
#include <fcntl.h>
#include <signal.h>

/* After this many lines, the tracer sends @lines_stopped and sends no more lines or changes. */
#define LINE_LIMIT 10000

int worlds_fd = -1;
struct worlds_frame *worlds_frames;
int worlds_depth;

static int frames_size;
static bool started;
static bool lines_stopped;
static long lines_sent;
static volatile sig_atomic_t stop_requested;

__attribute__((weak)) void worlds_stdout_start(void) {}
__attribute__((weak)) void worlds_stdout_drain(void) {}
__attribute__((weak)) void worlds_stopping(void) {}

/* Text that grows as it is written. */
struct text {
	char *s;
	size_t len, size;
};

static void text_add(struct text *t, const char *s, size_t len)
{
	if (t->len + len + 1 > t->size) {
		t->size = (t->len + len + 1) * 2;
		t->s = realloc(t->s, t->size);
	}
	memcpy(t->s + t->len, s, len);
	t->len += len;
	t->s[t->len] = '\0';
}

static void text_puts(struct text *t, const char *s) { text_add(t, s, strlen(s)); }

/* ---- The pipe ---- */

static struct text events;

void worlds_flush(void)
{
	size_t done = 0;
	while (done < events.len) {
		ssize_t n = write(worlds_fd, events.s + done, events.len - done);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			break;
		done += n;
	}
	events.len = 0;
}

/* Writes a field with tabs, new lines, carriage returns and backslashes escaped. */
static void add_field(struct text *t, const char *s, size_t len)
{
	size_t start = 0;
	for (size_t i = 0; i < len; i++) {
		const char *escape = NULL;
		switch (s[i]) {
		case '\t': escape = "\\t"; break;
		case '\n': escape = "\\n"; break;
		case '\r': escape = "\\r"; break;
		case '\\': escape = "\\\\"; break;
		}
		if (escape != NULL) {
			text_add(t, s + start, i - start);
			text_add(t, escape, 2);
			start = i + 1;
		}
	}
	text_add(t, s + start, len - start);
}

void worlds_send(const char *name, int count, const char **fields, const size_t *lens)
{
	if (worlds_fd < 0)
		return;
	text_puts(&events, name);
	for (int i = 0; i < count; i++) {
		text_add(&events, "\t", 1);
		add_field(&events, fields[i], lens != NULL ? lens[i] : strlen(fields[i]));
	}
	text_add(&events, "\n", 1);
	if (events.len > (1 << 16))
		worlds_flush();
}

/* ---- The last value sent for each variable ---- */

struct worlds_entry {
	struct worlds_entry *next;
	char *name;
	char *value;
	unsigned long pass;
};

static unsigned long name_hash(const char *s)
{
	unsigned long h = 5381;
	while (*s)
		h = h * 33 + (unsigned char) *s++;
	return h;
}

/* Stores the value, and says whether it differs from the one stored before. */
static bool map_update(struct worlds_map *m, const char *name, const char *value)
{
	if (m->size == 0) {
		m->size = 64;
		m->slots = calloc(m->size, sizeof *m->slots);
	}
	struct worlds_entry **slot = &m->slots[name_hash(name) % m->size];
	for (struct worlds_entry *e = *slot; e != NULL; e = e->next) {
		if (strcmp(e->name, name) == 0) {
			e->pass = m->pass;
			if (strcmp(e->value, value) == 0)
				return false;
			free(e->value);
			e->value = strdup(value);
			return true;
		}
	}
	struct worlds_entry *e = malloc(sizeof *e);
	e->name = strdup(name);
	e->value = strdup(value);
	e->pass = m->pass;
	e->next = *slot;
	*slot = e;
	if (++m->count > m->size * 2) {
		/* grow, so long arrays stay quick to look up */
		size_t size = m->size * 4;
		struct worlds_entry **slots = calloc(size, sizeof *slots);
		for (size_t i = 0; i < m->size; i++) {
			for (struct worlds_entry *x = m->slots[i], *next; x != NULL; x = next) {
				next = x->next;
				x->next = slots[name_hash(x->name) % size];
				slots[name_hash(x->name) % size] = x;
			}
		}
		free(m->slots);
		m->slots = slots;
		m->size = size;
	}
	return true;
}

/* Forgets the entries that the last check didn't see, such as deleted array elements, so they are sent again if they come back. */
static void map_sweep(struct worlds_map *m)
{
	for (size_t i = 0; i < m->size; i++) {
		for (struct worlds_entry **p = &m->slots[i], *e; (e = *p) != NULL; ) {
			if (e->pass == m->pass) {
				p = &e->next;
				continue;
			}
			*p = e->next;
			free(e->name);
			free(e->value);
			free(e);
			m->count--;
		}
	}
}

static void map_clear(struct worlds_map *m)
{
	for (size_t i = 0; i < m->size; i++) {
		for (struct worlds_entry *e = m->slots[i], *next; e != NULL; e = next) {
			next = e->next;
			free(e->name);
			free(e->value);
			free(e);
		}
		m->slots[i] = NULL;
	}
	m->count = 0;
}

/* ---- How values are shown ---- */

static void add_quoted(struct text *t, const char *s, size_t len)
{
	text_add(t, "\"", 1);
	for (size_t i = 0; i < len; i++) {
		switch (s[i]) {
		case '"': text_add(t, "\\\"", 2); break;
		case '\\': text_add(t, "\\\\", 2); break;
		case '\n': text_add(t, "\\n", 2); break;
		case '\t': text_add(t, "\\t", 2); break;
		case '\r': text_add(t, "\\r", 2); break;
		default: text_add(t, s + i, 1);
		}
	}
	text_add(t, "\"", 1);
}

/* A number as awk turns it into a string: an integer as it is, anything else through CONVFMT. */
static void add_number(struct text *t, double d)
{
	NODE *n = make_number(d);
	n = format_val(CONVFMT, CONVFMTidx, n);
	text_add(t, n->stptr, n->stlen);
	unref(n);
}

/* A string is shown in quotes, so "5" and 5 look different. */
static void add_value(struct text *t, NODE *v)
{
	if ((v->flags & REGEX) != 0) {
		text_add(t, "@/", 2);
		text_add(t, v->stptr, v->stlen);
		text_add(t, "/", 1);
		return;
	}
	if ((v->flags & USER_INPUT) != 0) {
		/* input that looks like a number is a number, shown as it was read */
		v = fixtype(v);
		if ((v->flags & NUMBER) != 0)
			text_add(t, v->stptr, v->stlen);
		else
			add_quoted(t, v->stptr, v->stlen);
		return;
	}
	if ((v->flags & (NUMBER|STRING)) == NUMBER || (v->flags & (STRING|STRCUR)) == 0)
		add_number(t, v->numbr);
	else
		add_quoted(t, v->stptr, v->stlen);
}

/* An index is shown as a number when it is an integer, and in quotes otherwise. */
static void add_index(struct text *t, NODE *index)
{
	if ((index->flags & (NUMBER|STRING)) == NUMBER && (index->flags & STRCUR) == 0) {
		add_number(t, index->numbr);
		return;
	}
	const char *s = index->stptr;
	size_t len = index->stlen, i = (len > 1 && s[0] == '-') ? 1 : 0;
	bool integer = len > i && (s[i] != '0' || len == i + 1);
	for (; integer && i < len; i++)
		integer = isdigit((unsigned char) s[i]);
	if (integer)
		text_add(t, s, len);
	else
		add_quoted(t, s, len);
}

/* ---- Finding what changed ---- */

static struct worlds_map global_values;
static NODE **globals;
static size_t nglobals;

/* The program's own global variables: everything outside the awk built-ins and the libraries' namespaces. */
static void find_globals(void)
{
	static const char *const skip[] = { "ENVIRON", "PROCINFO", "SYMTAB", "FUNCTAB", NULL };
	NODE **list = variable_list();
	size_t count = 0;
	while (list[count] != NULL)
		count++;
	globals = calloc(count + 1, sizeof *globals);
	for (size_t i = 0; i < count; i++) {
		NODE *r = list[i];
		bool skipped = r->vname == NULL || is_std_var(r->vname) || strstr(r->vname, "::") != NULL;
		for (int j = 0; ! skipped && skip[j] != NULL; j++)
			skipped = strcmp(r->vname, skip[j]) == 0;
		if (! skipped && (r->type == Node_var || r->type == Node_var_new || r->type == Node_var_array))
			globals[nglobals++] = r;
	}
	efree(list);
}

static void compare_value(struct worlds_map *m, struct text *name, NODE *value, long line)
{
	static struct text shown;
	shown.len = 0;
	text_add(&shown, "", 0);
	add_value(&shown, value);
	if (map_update(m, name->s, shown.s)) {
		char ln[32];
		snprintf(ln, sizeof ln, "%ld", line);
		const char *f[3] = { ln, name->s, shown.s };
		worlds_send("@variable_changed", 3, f, NULL);
	}
}

static void check_array(struct worlds_map *m, struct text *name, NODE *array, long line)
{
	if (assoc_empty(array))
		return;
	unsigned long count = assoc_length(array);
	NODE **list = assoc_list(array, "@unsorted", ASORTI);
	size_t base = name->len;
	for (unsigned long i = 0; i < count; i++) {
		NODE *index = list[2 * i], *value = list[2 * i + 1];
		name->len = base;
		text_add(name, "[", 1);
		add_index(name, index);
		text_add(name, "]", 1);
		if (value->type == Node_var_array)
			check_array(m, name, value, line);
		else if (value->type == Node_val)
			compare_value(m, name, value, line);
	}
	for (unsigned long i = 0; i < count; i++)
		unref(list[2 * i]);
	efree(list);
	name->len = base;
	name->s[base] = '\0';
}

static void check_variable(struct worlds_map *m, const char *var_name, NODE *var, long line)
{
	static struct text name;
	name.len = 0;
	text_puts(&name, var_name);
	if (var->type == Node_var)
		compare_value(m, &name, var->var_value, line);
	else if (var->type == Node_var_array)
		check_array(m, &name, var, line);
}

/* Sends each global, and each of the frame's locals, that differs from the value sent last. */
static void send_changes(struct worlds_frame *f, long line)
{
	if (lines_stopped || line <= 0)
		return;
	global_values.pass++;
	for (size_t i = 0; i < nglobals; i++)
		check_variable(&global_values, globals[i]->vname, globals[i], line);
	map_sweep(&global_values);
	if (f->func != NULL && f->locals != NULL) {
		f->vars.pass++;
		for (int i = 0; i < f->func->param_cnt; i++)
			check_variable(&f->vars, f->func->fparms[i].param, f->locals[i], line);
		map_sweep(&f->vars);
	}
}

struct worlds_frame *worlds_main_frame(void)
{
	for (int i = worlds_depth; i >= 0; i--)
		if (worlds_frames[i].main)
			return &worlds_frames[i];
	return NULL;
}

void worlds_send_changes(void)
{
	struct worlds_frame *f = worlds_main_frame();
	if (f != NULL)
		send_changes(f, f->line);
}

/* ---- The stack of calls ---- */

static void reset_frame(struct worlds_frame *f)
{
	struct worlds_map vars = f->vars;
	map_clear(&vars);
	memset(f, 0, sizeof *f);
	f->vars = vars;
}

static struct worlds_frame *push_frame(void)
{
	if (worlds_depth + 1 >= frames_size) {
		int old = frames_size;
		frames_size *= 2;
		worlds_frames = realloc(worlds_frames, frames_size * sizeof *worlds_frames);
		memset(worlds_frames + old, 0, (frames_size - old) * sizeof *worlds_frames);
	}
	struct worlds_frame *f = &worlds_frames[++worlds_depth];
	reset_frame(f);
	return f;
}

static void pop_frames(int depth)
{
	while (worlds_depth > depth)
		reset_frame(&worlds_frames[worlds_depth--]);
}

static bool is_main(const char *file)
{
	static const char *last;
	static bool last_main;
	if (file == NULL)
		return false;
	if (file != last) {
		const char *base = strrchr(file, '/');
		last = file;
		last_main = strcmp(base != NULL ? base + 1 : file, "main.awk") == 0;
	}
	return last_main;
}

/* Says whether a call goes to a function in main.awk, so the events can wait. */
static bool calls_main(INSTRUCTION *pc)
{
	if (pc->opcode != Op_func_call)
		return false;
	NODE *f = pc->func_body != NULL ? pc->func_body : lookup(pc->func_name);
	return f != NULL && f->type == Node_func && is_main(f->code_ptr->source_file);
}

/* ---- Lines ---- */

/*
 * A jump that lands on an instruction that has already run during this run of the
 * line starts the line again, so a loop on one line sends its line each time round.
 */
static void note_landing(struct worlds_frame *f, INSTRUCTION *pc)
{
	for (int i = 0; i < f->nran; i++) {
		if (f->ran[i] == pc) {
			f->again = true;
			return;
		}
	}
}

static void start_line(struct worlds_frame *f, long line)
{
	worlds_stdout_drain();
	bool first = f->line == 0;
	if (! first)
		send_changes(f, f->line);
	f->line = line;
	f->again = false;
	f->nran = 0;
	if (lines_stopped)
		return;

	char ln[32];
	snprintf(ln, sizeof ln, "%ld", line);
	const char *fields[1] = { ln };
	worlds_send("@line_started", 1, fields, NULL);
	/* the first line of a function shows the values it was called with */
	if (first)
		send_changes(f, line);
	if (++lines_sent >= LINE_LIMIT) {
		worlds_send("@lines_stopped", 1, fields, NULL);
		lines_stopped = true;
		worlds_flush();
	}
}

/* Sends everything that is waiting, before the program ends. */
static void finish(void)
{
	worlds_stdout_drain();
	worlds_send_changes();
	worlds_flush();
}

static void on_term(int sig)
{
	(void) sig;
	stop_requested = true;
}

/* The caller has asked the program to stop, usually because it ran for too long. */
static void stop_now(void)
{
	finish();
	worlds_stopping();
	worlds_flush();
	signal(SIGTERM, SIG_DFL);
	raise(SIGTERM);
}

static void at_exit(void)
{
	worlds_stdout_drain();
	worlds_flush();
}

static void start(void)
{
	started = true;
	frames_size = 16;
	worlds_frames = calloc(frames_size, sizeof *worlds_frames);
	worlds_depth = 0;
	find_globals();

	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_term;
	sa.sa_flags = SA_RESTART;
	sigaction(SIGTERM, &sa, NULL);
	atexit(at_exit);
	worlds_stdout_start();
}

static int worlds_pre(INSTRUCTION **pi)
{
	INSTRUCTION *pc = *pi;
	if (! started)
		start();
	if (stop_requested)
		stop_now();

	struct worlds_frame *f = &worlds_frames[worlds_depth];
	switch (pc->opcode) {
	case Op_rule:
		/* each rule starts at the bottom of the stack */
		pop_frames(0);
		f = &worlds_frames[0];
		reset_frame(f);
		f->rule = pc->in_rule;
		f->main = is_main(pc->source_file);
		return true;
	case Op_func:
		f = push_frame();
		f->func = frame_ptr->func_node;
		f->locals = frame_ptr->stack;
		f->main = is_main(pc->source_file);
		return true;
	case Op_K_return:
		if (f->main) {
			worlds_stdout_drain();
			send_changes(f, f->line);
		}
		pop_frames(worlds_depth > 0 ? worlds_depth - 1 : 0);
		return true;
	case Op_atexit:
		finish();
		pop_frames(0);
		worlds_frames[0].main = false;
		return true;
	case Op_K_exit:
		/* exit frees every frame on its way to the END rules, so the locals must be sent first */
		if (! f->main) {
			finish();
			pop_frames(0);
			return true;
		}
		break;
	default:
		break;
	}

	if (! f->main)
		return true;

	if (f->prev != NULL && pc != f->prev->nexti)
		note_landing(f, pc);
	f->prev = pc;
	if (pc->source_line > 0 && (pc->source_line != f->line || f->again))
		start_line(f, pc->source_line);
	if (f->nran < (int) (sizeof f->ran / sizeof f->ran[0]))
		f->ran[f->nran++] = pc;

	switch (pc->opcode) {
	case Op_func_call:
	case Op_indirect_func_call:
		worlds_stdout_drain();
		send_changes(f, f->line);
		if (! calls_main(pc))
			worlds_flush();
		break;
	case Op_K_exit:
		finish();
		pop_frames(0);
		break;
	default:
		break;
	}
	return true;
}

__attribute__((constructor)) static void worlds_init(void)
{
	const char *fd = getenv("WORLDS_FD");
	if (fd == NULL || *fd == '\0' || fcntl(atoi(fd), F_GETFD) < 0)
		return;
	worlds_fd = atoi(fd);
	register_exec_hook(worlds_pre, NULL);
}
