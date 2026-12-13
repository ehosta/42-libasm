#define _DEFAULT_SOURCE
#include "../include/unit.h"
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct s_list
{
	void *data;
	struct s_list *next;
} t_list;

// The subject writes the comparison as int (*cmp)(); it is called as
// cmp(list_ptr->data, data_ref), so it is declared with that prototype here.
extern void ft_list_remove_if(t_list **begin_list, void *data_ref,
							  int (*cmp)(void *, void *),
							  void (*free_fct)(void *));

#define BIG_LEN 200000

// Seconds before a test is killed: an endless loop shows up as a failure
// instead of hanging the tester.
#define TIMEOUT 10

typedef int (*Cmp_t)(void *, void *);
typedef void (*Free_t)(void *);

// ALLOCATOR
///////////////////////////////////////
//
// This file defines malloc, free, calloc and realloc itself, so every
// allocation of the program comes from the arena below, and every block
// ft_list_remove_if gives to free is checked:
// - a pointer malloc never returned, or a block freed twice, is counted
//   instead of corrupting a real heap,
// - a freed block is filled with FREED_POISON, so reading an element after
//   freeing it (its next field, typically) gives a non-canonical pointer and
//   crashes instead of working by luck,
// - the tests can tell, for every element, whether its block was freed.
// malloc and free are reached through the assembly stubs further down, which
// also check the stack alignment at the call and clobber every caller-saved
// register on return, as a real libc may.
// __wrap_malloc and __wrap_free are aliases, so the file still links if the
// tester ever builds it with -Wl,--wrap=malloc.

#define ARENA_SIZE ((size_t)64 << 20)
#define MAGIC 0x6c697374u
#define LIVE 1u
#define FREED 2u
#define POISON 0xab
#define FREED_POISON 0xdd

typedef struct Header
{
	size_t size;
	uint32_t magic;
	uint32_t state;
} Header_t;

static unsigned char g_arena[ARENA_SIZE] __attribute__((aligned(16)));
static size_t g_used;

static size_t g_free_calls;
static size_t g_bad_free;
static size_t g_double_free;

// Number of calls to a stub (malloc, free, dirty callbacks) made with a
// misaligned stack (rsp + 8 not a multiple of 16 at the call).
uint64_t unit_misaligned;

void *unit_malloc(size_t size)
{
	const size_t rounded = (size + 15) & ~(size_t)15;

	if (size > ARENA_SIZE || rounded + sizeof(Header_t) > ARENA_SIZE - g_used)
	{
		errno = ENOMEM;
		return NULL;
	}
	Header_t *h = (Header_t *)(g_arena + g_used);
	g_used += sizeof(Header_t) + rounded;
	h->size = size;
	h->magic = MAGIC;
	h->state = LIVE;
	memset(h + 1, POISON, size);
	return h + 1;
}

// The header of a block malloc returned, or NULL for any other pointer.
static Header_t *header_of(const void *p)
{
	const uintptr_t addr = (uintptr_t)p;
	const uintptr_t start = (uintptr_t)g_arena + sizeof(Header_t);

	if (addr < start || addr >= (uintptr_t)g_arena + g_used ||
		(addr - start) % 16 != 0)
		return NULL;
	Header_t *h = (Header_t *)p - 1;
	return h->magic == MAGIC ? h : NULL;
}

static bool is_live(const void *p)
{
	const Header_t *h = header_of(p);
	return h && h->state == LIVE;
}

static bool is_freed(const void *p)
{
	const Header_t *h = header_of(p);
	return h && h->state == FREED;
}

void unit_free(void *p)
{
	if (p == NULL)
		return;
	Header_t *h = header_of(p);
	if (h == NULL)
	{
		g_bad_free++;
		return;
	}
	if (h->state != LIVE)
	{
		g_double_free++;
		return;
	}
	h->state = FREED;
	memset(p, FREED_POISON, h->size);
	g_free_calls++;
}

void *calloc(size_t nmemb, size_t size)
{
	if (size && nmemb > SIZE_MAX / size)
	{
		errno = ENOMEM;
		return NULL;
	}
	void *p = unit_malloc(nmemb * size);
	if (p)
		memset(p, 0, nmemb * size);
	return p;
}

void *realloc(void *p, size_t size)
{
	if (p == NULL)
		return unit_malloc(size);
	const Header_t *h = header_of(p);
	if (h == NULL)
		return NULL;
	void *q = unit_malloc(size);
	if (q)
	{
		memcpy(q, p, h->size < size ? h->size : size);
		unit_free(p);
	}
	return q;
}

// CALLBACKS
///////////////////////////////////////

// Elements: node i is g_nodes[i], its data is &g_vals[i]. data_ref is
// &g_ref, a pointer that is never in the list: elements are removed because
// cmp says so, not because their data is the same pointer.
#define REF 1000

static t_list *g_nodes[BIG_LEN];
static int g_vals[BIG_LEN];
static bool g_remove[BIG_LEN];
static unsigned char g_data_freed[BIG_LEN];
static int g_ref = REF;
static size_t g_len;

static size_t g_cmp_calls;
static size_t g_cmp_bad_args;
static size_t g_cmp_on_freed;
static size_t g_free_fct_calls;
static size_t g_free_fct_bad_args;
static size_t g_free_fct_after_free;

// Index i when p is &g_vals[i], i < g_len; g_len otherwise.
static size_t val_index(const void *p)
{
	const uintptr_t a = (uintptr_t)p, start = (uintptr_t)g_vals;
	if (a < start || a >= start + g_len * sizeof(int) ||
		(a - start) % sizeof(int) != 0)
		return g_len;
	return (a - start) / sizeof(int);
}

// cmp(list_ptr->data, data_ref): the first argument must be the data of an
// element still in the list, the second data_ref itself.
int cmp_spy(void *data, void *ref)
{
	const size_t i = val_index(data);

	g_cmp_calls++;
	if (i == g_len || ref != &g_ref)
	{
		g_cmp_bad_args++;
		return 1;
	}
	if (!is_live(g_nodes[i]))
		g_cmp_on_freed++;
	const int x = g_vals[i], y = *(int *)ref;
	return (x > y) - (x < y);
}

// free_fct(list_ptr->data): only the data of an element, once, and before
// the element itself is freed (the subject's order).
void free_fct_spy(void *data)
{
	const size_t i = val_index(data);

	g_free_fct_calls++;
	if (i == g_len)
	{
		g_free_fct_bad_args++;
		return;
	}
	if (!is_live(g_nodes[i]))
		g_free_fct_after_free++;
	g_data_freed[i]++;
}

// Only zero means "equal": huge values, and values whose low byte is 0 (an
// implementation that tests al sees "equal").
static int cmp_huge(void *a, void *b)
{
	const int s = cmp_spy(a, b);
	return s > 0 ? INT_MAX : s < 0 ? INT_MIN : 0;
}

static int cmp_low_byte_zero(void *a, void *b)
{
	const int s = cmp_spy(a, b);
	return s > 0 ? 0x100 : s < 0 ? -0x100 : 0;
}

// Assembly stubs. Each one counts calls made with a misaligned stack, calls
// its C target on an aligned stack, then clobbers every caller-saved
// register it is allowed to (rcx, rdx, rsi, rdi, r8-r11, and rax when it
// returns nothing):
// - malloc / free -> unit_malloc / unit_free,
// - unit_dirty_cmp -> cmp_spy, returning the int in eax with garbage in the
//   upper half of rax (a zero result looks non-zero in rax, a negative one
//   looks positive),
// - unit_dirty_free_fct -> free_fct_spy.
int unit_dirty_cmp(void *data, void *ref);
void unit_dirty_free_fct(void *data);

#define STUB_ENTRY(name) STUB_ENTRY2(name, name "_entry")

#define STUB_ENTRY2(name, alias)                                               \
	".globl " name "\n"                                                        \
	".type " name ", @function\n"                                              \
	".globl " alias "\n"                                                       \
	".type " alias ", @function\n" name ":\n" alias ":\n"                      \
	"	mov %rsp, %rax\n"                                                      \
	"	and $15, %eax\n"                                                       \
	"	cmp $8, %eax\n"                                                        \
	"	je 1f\n"                                                               \
	"	incq unit_misaligned(%rip)\n"                                          \
	"1:	push %rbp\n"                                                           \
	"	mov %rsp, %rbp\n"                                                      \
	"	and $-16, %rsp\n"

#define STUB_CALL(target)                                                      \
	"	call " target "\n"                                                     \
	"	mov %rbp, %rsp\n"                                                      \
	"	pop %rbp\n"

#define STUB_TRASH_RAX "	movabs $0xdeadbeefdeadbeef, %rax\n"

#define STUB_DIRTY_INT                                                         \
	"	mov %eax, %eax\n"                                                      \
	"	test %eax, %eax\n"                                                     \
	"	js 1f\n"                                                               \
	"	movabs $0x8000000100000000, %rcx\n"                                    \
	"	or %rcx, %rax\n"                                                       \
	"1:\n"

#define STUB_CLOBBER_RETURN                                                    \
	"	movabs $0xdeadbeefdeadbeef, %rcx\n"                                    \
	"	mov %rcx, %rdx\n"                                                      \
	"	mov %rcx, %rsi\n"                                                      \
	"	mov %rcx, %rdi\n"                                                      \
	"	mov %rcx, %r8\n"                                                       \
	"	mov %rcx, %r9\n"                                                       \
	"	mov %rcx, %r10\n"                                                      \
	"	mov %rcx, %r11\n"                                                      \
	"	ret\n"

__asm__(".text\n"
		// malloc -> unit_malloc
		STUB_ENTRY2("malloc", "__wrap_malloc")
		STUB_CALL("unit_malloc")
		STUB_CLOBBER_RETURN
		// free -> unit_free
		STUB_ENTRY2("free", "__wrap_free")
		STUB_CALL("unit_free")
		STUB_TRASH_RAX
		STUB_CLOBBER_RETURN
		// unit_dirty_cmp -> cmp_spy
		STUB_ENTRY("unit_dirty_cmp")
		STUB_CALL("cmp_spy")
		STUB_DIRTY_INT
		STUB_CLOBBER_RETURN
		// unit_dirty_free_fct -> free_fct_spy
		STUB_ENTRY("unit_dirty_free_fct")
		STUB_CALL("free_fct_spy")
		STUB_TRASH_RAX
		STUB_CLOBBER_RETURN);

// ABI CHECK
///////////////////////////////////////

// unit_checked_call(fn, a, b, c, d) calls fn(a, b, c, d) with known values in
// every callee-saved register (rbx, rbp, r12-r15) and sets unit_clobbered to
// a bit mask of those fn did not give back (System V AMD64 ABI).
uint64_t unit_clobbered;
uint64_t unit_checked_call(void (*fn)(void), uint64_t a, uint64_t b,
						   uint64_t c, uint64_t d);
__asm__(".text\n"
		".globl unit_checked_call\n"
		".type unit_checked_call, @function\n"
		"unit_checked_call:\n"
		"	push %rbx\n"
		"	push %rbp\n"
		"	push %r12\n"
		"	push %r13\n"
		"	push %r14\n"
		"	push %r15\n"
		"	sub $8, %rsp\n"
		"	mov %rdi, %rax\n"
		"	mov %rsi, %rdi\n"
		"	mov %rdx, %rsi\n"
		"	mov %rcx, %rdx\n"
		"	mov %r8, %rcx\n"
		"	movabs $0x5ca1ab1e00000001, %rbx\n"
		"	movabs $0x5ca1ab1e00000002, %rbp\n"
		"	movabs $0x5ca1ab1e00000003, %r12\n"
		"	movabs $0x5ca1ab1e00000004, %r13\n"
		"	movabs $0x5ca1ab1e00000005, %r14\n"
		"	movabs $0x5ca1ab1e00000006, %r15\n"
		"	call *%rax\n"
		"	xor %r11d, %r11d\n"
		"	movabs $0x5ca1ab1e00000001, %r10\n"
		"	cmp %r10, %rbx\n"
		"	je 1f\n"
		"	or $1, %r11\n"
		"1:	movabs $0x5ca1ab1e00000002, %r10\n"
		"	cmp %r10, %rbp\n"
		"	je 1f\n"
		"	or $2, %r11\n"
		"1:	movabs $0x5ca1ab1e00000003, %r10\n"
		"	cmp %r10, %r12\n"
		"	je 1f\n"
		"	or $4, %r11\n"
		"1:	movabs $0x5ca1ab1e00000004, %r10\n"
		"	cmp %r10, %r13\n"
		"	je 1f\n"
		"	or $8, %r11\n"
		"1:	movabs $0x5ca1ab1e00000005, %r10\n"
		"	cmp %r10, %r14\n"
		"	je 1f\n"
		"	or $16, %r11\n"
		"1:	movabs $0x5ca1ab1e00000006, %r10\n"
		"	cmp %r10, %r15\n"
		"	je 1f\n"
		"	or $32, %r11\n"
		"1:	mov %r11, unit_clobbered(%rip)\n"
		"	add $8, %rsp\n"
		"	pop %r15\n"
		"	pop %r14\n"
		"	pop %r13\n"
		"	pop %r12\n"
		"	pop %rbp\n"
		"	pop %rbx\n"
		"	ret\n"
		".size unit_checked_call, .-unit_checked_call\n");

static bool callee_saved_ok(void)
{
	static const char *names[] = {"rbx", "rbp", "r12", "r13", "r14", "r15"};

	if (unit_clobbered == 0)
		return true;
	fprintf(stderr, "  callee-saved registers not restored:");
	for (int i = 0; i < 6; i++)
		if (unit_clobbered & ((uint64_t)1 << i))
			fprintf(stderr, " %s", names[i]);
	fprintf(stderr, "\n");
	return false;
}

// HELPERS
///////////////////////////////////////

// Runs a test in a child process, so a crash (segfault, use after free...)
// or an endless loop is reported as a failure of that test instead of
// killing every test after it.
static bool isolated(bool (*test)(void))
{
	fflush(NULL);
	pid_t pid = fork();
	if (pid == 0)
	{
		alarm(TIMEOUT);
		_exit(test() ? 0 : 1);
	}
	int status;
	if (pid < 0 || waitpid(pid, &status, 0) < 0)
		return false;
	if (WIFSIGNALED(status) && WTERMSIG(status) == SIGALRM)
		fprintf(stderr, "  timed out after %ds (endless loop?)\n", TIMEOUT);
	else if (WIFSIGNALED(status))
		fprintf(stderr, "  crashed: signal %d (%s)\n", WTERMSIG(status),
				strsignal(WTERMSIG(status)));
	return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// Builds a list of n malloc'ed elements; element i is to be removed when
// pattern[i]. Kept elements get values on both sides of REF (REF - 1, REF + 1,
// ...), so a test on the sign of cmp instead of zero shows.
static t_list *build(const bool *pattern, size_t n)
{
	t_list *head = NULL;

	g_len = n;
	for (size_t i = 0; i < n; i++)
	{
		g_remove[i] = pattern[i];
		g_vals[i] = pattern[i] ? REF : i % 2 ? REF + 1 + (int)(i % 7) : REF - 1;
		g_data_freed[i] = 0;
	}
	for (size_t i = n; i-- > 0;)
	{
		t_list *node = unit_malloc(sizeof(t_list));
		if (node == NULL)
			return NULL;
		node->data = &g_vals[i];
		node->next = head;
		g_nodes[i] = node;
		head = node;
	}
	g_free_calls = 0;
	g_bad_free = 0;
	g_double_free = 0;
	g_cmp_calls = 0;
	g_cmp_bad_args = 0;
	g_cmp_on_freed = 0;
	g_free_fct_calls = 0;
	g_free_fct_bad_args = 0;
	g_free_fct_after_free = 0;
	unit_misaligned = 0;
	return head;
}

static void print_pattern(size_t n)
{
	fprintf(stderr, "  list (x = to remove, . = to keep): ");
	for (size_t i = 0; i < n && i < 64; i++)
		fputc(g_remove[i] ? 'x' : '.', stderr);
	fprintf(stderr, n > 64 ? "...\n" : "\n");
}

// After the call:
// - the list holds exactly the kept elements, in their original order, as
//   the same nodes with the same data, then NULL,
// - every removed element had free_fct called once on its data, then its
//   node given to free, once,
// - no kept element was freed in any way,
// - cmp, free_fct and free were never given anything else, and nothing was
//   done to an element after it was freed.
static bool removed_ok(const t_list *head, size_t n)
{
	size_t removed = 0;

	if (g_cmp_bad_args || g_cmp_on_freed || g_free_fct_bad_args ||
		g_free_fct_after_free || g_bad_free || g_double_free)
	{
		fprintf(stderr,
				"  cmp: %zu bad args, %zu on a freed element; free_fct: %zu "
				"bad args, %zu after the element was freed; free: %zu "
				"invalid, %zu double\n",
				g_cmp_bad_args, g_cmp_on_freed, g_free_fct_bad_args,
				g_free_fct_after_free, g_bad_free, g_double_free);
		return false;
	}
	for (size_t i = 0; i < n; i++)
	{
		if (!g_remove[i])
		{
			if (head != g_nodes[i] || !is_live(head) ||
				head->data != &g_vals[i])
			{
				fprintf(stderr, "  kept element #%zu: %s\n", i,
						head == NULL			  ? "missing (list too short)"
						: head != g_nodes[i]	  ? "wrong node in its place"
						: !is_live(head)		  ? "node was freed"
												  : "data was changed");
				return false;
			}
			if (g_data_freed[i])
			{
				fprintf(stderr, "  kept element #%zu: free_fct called\n", i);
				return false;
			}
			head = head->next;
			continue;
		}
		removed++;
		if (g_data_freed[i] != 1 || !is_freed(g_nodes[i]))
		{
			fprintf(stderr,
					"  removed element #%zu: free_fct called %d times "
					"(want 1), node %s\n",
					i, g_data_freed[i],
					is_freed(g_nodes[i]) ? "freed" : "NOT freed");
			return false;
		}
	}
	if (head != NULL)
	{
		fprintf(stderr, "  list too long (last next is not NULL)\n");
		return false;
	}
	if (g_free_fct_calls != removed || g_free_calls != removed)
	{
		fprintf(stderr, "  %zu removed: free_fct called %zu times, free %zu\n",
				removed, g_free_fct_calls, g_free_calls);
		return false;
	}
	return true;
}

static bool removes_with(const bool *pattern, size_t n, Cmp_t cmp, Free_t fct)
{
	t_list *head = build(pattern, n);

	ft_list_remove_if(&head, &g_ref, cmp, fct);
	if (!removed_ok(head, n))
	{
		print_pattern(n);
		return false;
	}
	if (unit_misaligned)
	{
		fprintf(stderr, "  a callback or free called with a misaligned "
						"stack\n");
		return false;
	}
	return true;
}

static bool removes(const bool *pattern, size_t n)
{
	return removes_with(pattern, n, cmp_spy, free_fct_spy);
}

#define X true
#define O false

// TESTS
///////////////////////////////////////

// Empty list: stays NULL, no callback is called.
static bool rm_empty(void)
{
	t_list *head = build(NULL, 0);

	ft_list_remove_if(&head, &g_ref, cmp_spy, free_fct_spy);
	if (head != NULL || g_cmp_calls || g_free_fct_calls || g_free_calls)
	{
		fprintf(stderr, "  head=%p, %zu cmp, %zu free_fct, %zu free\n",
				(void *)head, g_cmp_calls, g_free_fct_calls, g_free_calls);
		return false;
	}
	return true;
}

static bool rm_single(void)
{
	return removes((bool[]){O}, 1) && removes((bool[]){X}, 1);
}

static bool rm_none(void) { return removes((bool[]){O, O, O, O, O}, 5); }

static bool rm_all(void) { return removes((bool[]){X, X, X, X, X}, 5); }

static bool rm_head(void)
{
	return removes((bool[]){X, O, O, O}, 4) &&
		   removes((bool[]){X, X, X, O, O}, 5);
}

static bool rm_tail(void)
{
	return removes((bool[]){O, O, O, X}, 4) &&
		   removes((bool[]){O, O, X, X, X}, 5);
}

static bool rm_middle(void)
{
	return removes((bool[]){O, X, O, O}, 4) &&
		   removes((bool[]){O, X, X, X, O}, 5);
}

static bool rm_alternating(void)
{
	return removes((bool[]){X, O, X, O, X, O, X}, 7) &&
		   removes((bool[]){O, X, O, X, O, X, O}, 7);
}

// Every remove/keep pattern for every length up to 12 (8191 lists).
static bool rm_all_patterns(void)
{
	bool pattern[12];

	for (size_t n = 1; n <= 12; n++)
		for (uint32_t mask = 0; mask < (1u << n); mask++)
		{
			for (size_t i = 0; i < n; i++)
				pattern[i] = (mask >> i) & 1;
			if (!removes(pattern, n))
				return false;
		}
	return true;
}

// Only zero means "remove": INT_MAX / INT_MIN, and values whose low byte is
// 0 (0x100 / -0x100).
static bool rm_cmp_values(void)
{
	static const bool pattern[] = {X, O, O, X, O, X, X, O};
	const size_t n = sizeof(pattern) / sizeof(*pattern);

	return removes_with(pattern, n, cmp_huge, free_fct_spy) &&
		   removes_with(pattern, n, cmp_low_byte_zero, free_fct_spy);
}

// cmp and free_fct behind stubs that clobber every caller-saved register
// (cmp leaves garbage in the upper half of rax) and check the stack
// alignment at each call.
static bool rm_dirty_callbacks(void)
{
	bool pattern[10];

	for (uint32_t mask = 0; mask < (1u << 10); mask++)
	{
		for (size_t i = 0; i < 10; i++)
			pattern[i] = (mask >> i) & 1;
		if (!removes_with(pattern, 10, unit_dirty_cmp, unit_dirty_free_fct))
			return false;
	}
	return true;
}

// The use the subject has in mind: strings, compared with strcmp, freed with
// free.
static int cmp_str(void *a, void *b) { return strcmp(a, b); }

static bool rm_strings(void)
{
	static const char *words[] = {"bad", "good", "bad",	 "", "bad",
								  "ba",	 "bad!", "good", "bad"};
	const size_t n = sizeof(words) / sizeof(*words);
	char *copies[sizeof(words) / sizeof(*words)];
	t_list *nodes[sizeof(words) / sizeof(*words)];
	t_list *head = NULL;

	for (size_t i = n; i-- > 0;)
	{
		const size_t len = strlen(words[i]) + 1;
		copies[i] = unit_malloc(len);
		nodes[i] = unit_malloc(sizeof(t_list));
		memcpy(copies[i], words[i], len);
		nodes[i]->data = copies[i];
		nodes[i]->next = head;
		head = nodes[i];
	}
	g_bad_free = g_double_free = g_free_calls = 0;
	ft_list_remove_if(&head, "bad", cmp_str, free);
	for (size_t i = 0; i < n; i++)
	{
		const bool gone = strcmp(words[i], "bad") == 0;
		if (gone != is_freed(copies[i]) || gone != is_freed(nodes[i]))
		{
			fprintf(stderr, "  \"%s\" (#%zu): string %s, node %s\n", words[i],
					i, is_freed(copies[i]) ? "freed" : "kept",
					is_freed(nodes[i]) ? "freed" : "kept");
			return false;
		}
		if (gone)
			continue;
		if (head != nodes[i] || head->data != copies[i])
		{
			fprintf(stderr, "  \"%s\" (#%zu) not in its place\n", words[i], i);
			return false;
		}
		head = head->next;
	}
	return head == NULL && g_free_calls == 8 && !g_bad_free && !g_double_free;
}

// data and data_ref are only ever handed to cmp and free_fct, never
// dereferenced: here they are non-canonical pointers, compared by value.
static size_t g_opaque_freed;

static int cmp_ptr(void *a, void *b) { return a != b; }

static void free_count(void *p)
{
	(void)p;
	g_opaque_freed++;
}

static bool rm_opaque_data(void)
{
	void *const ref = (void *)(uintptr_t)0xdead0000000000aaull;
	void *const other = (void *)(uintptr_t)0xdead0000000000bbull;
	void *const data[] = {ref, other, ref, ref, other, ref};
	t_list *head = NULL;

	for (size_t i = 6; i-- > 0;)
	{
		t_list *node = unit_malloc(sizeof(t_list));
		node->data = data[i];
		node->next = head;
		head = node;
	}
	ft_list_remove_if(&head, ref, cmp_ptr, free_count);
	return head && head->data == other && head->next &&
		   head->next->data == other && head->next->next == NULL &&
		   g_opaque_freed == 4;
}

// Long lists: every third element removed (head included), then a list
// where every element goes.
static bool rm_big(void)
{
	static bool pattern[BIG_LEN];

	for (size_t i = 0; i < BIG_LEN; i++)
		pattern[i] = i % 3 == 0;
	if (!removes(pattern, BIG_LEN))
		return false;
	for (size_t i = 0; i < BIG_LEN / 2; i++)
		pattern[i] = true;
	return removes(pattern, BIG_LEN / 2);
}

// rbx, rbp and r12-r15 hold the same values after the call (System V ABI).
static bool rm_callee_saved(void)
{
	t_list *head = build((bool[]){X, O, X, O, O, X}, 6);

	unit_checked_call((void (*)(void))ft_list_remove_if,
					  (uint64_t)(uintptr_t)&head, (uint64_t)(uintptr_t)&g_ref,
					  (uint64_t)(uintptr_t)cmp_spy,
					  (uint64_t)(uintptr_t)free_fct_spy);
	return callee_saved_ok() && removed_ok(head, 6);
}

int main(void)
{
	ASSERT("ft_list_remove_if empty list", isolated(rm_empty));
	ASSERT("ft_list_remove_if one element", isolated(rm_single));
	ASSERT("ft_list_remove_if nothing to remove", isolated(rm_none));
	ASSERT("ft_list_remove_if everything removed", isolated(rm_all));
	ASSERT("ft_list_remove_if head", isolated(rm_head));
	ASSERT("ft_list_remove_if tail", isolated(rm_tail));
	ASSERT("ft_list_remove_if middle", isolated(rm_middle));
	ASSERT("ft_list_remove_if alternating", isolated(rm_alternating));
	ASSERT("ft_list_remove_if every pattern (n <= 12)",
		   isolated(rm_all_patterns));
	ASSERT("ft_list_remove_if only cmp == 0 removes", isolated(rm_cmp_values));
	ASSERT("ft_list_remove_if callbacks clobber registers",
		   isolated(rm_dirty_callbacks));
	ASSERT("ft_list_remove_if strings, strcmp and free", isolated(rm_strings));
	ASSERT("ft_list_remove_if data never dereferenced",
		   isolated(rm_opaque_data));
	ASSERT("ft_list_remove_if long list", isolated(rm_big));
	ASSERT("ft_list_remove_if callee-saved registers",
		   isolated(rm_callee_saved));
}
