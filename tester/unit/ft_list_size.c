#define _DEFAULT_SOURCE
#include "../include/unit.h"
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct s_list
{
	void *data;
	struct s_list *next;
} t_list;

extern unsigned int ft_list_size(t_list *begin_list);

// Longest list: more than 2^16 and 2^18 elements, to catch a counter kept in
// a 16-bit register.
#define BIG_LEN 300000

// Seconds before a test is killed: a list walk that never ends shows up as a
// failure instead of hanging the tester.
#define TIMEOUT 10

static t_list g_pool[BIG_LEN];
static t_list g_snapshot[BIG_LEN];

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

// Runs a test in a child process, so a crash (segfault...) or an endless
// loop is reported as a failure of that test instead of killing every test
// after it.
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

// Maps 3 pages, makes the first and last PROT_NONE and returns the middle one:
// any access outside the middle page segfaults.
static char *guarded_page(size_t *page)
{
	*page = (size_t)sysconf(_SC_PAGESIZE);
	char *map = mmap(NULL, *page * 3, PROT_READ | PROT_WRITE,
					 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (map == MAP_FAILED)
		return NULL;
	if (mprotect(map, *page, PROT_NONE) ||
		mprotect(map + 2 * *page, *page, PROT_NONE))
	{
		munmap(map, *page * 3);
		return NULL;
	}
	return map + *page;
}

static void release_page(char *mid, size_t page)
{
	munmap(mid - page, page * 3);
}

// Links g_pool[0..n) in order; each node's data points at the node itself.
static t_list *chain(size_t n)
{
	for (size_t i = 0; i < n; i++)
	{
		g_pool[i].data = &g_pool[i];
		g_pool[i].next = i + 1 < n ? &g_pool[i + 1] : NULL;
	}
	return n ? &g_pool[0] : NULL;
}

// ft_list_size(list) == want, and the nodes are left untouched.
static bool size_is(t_list *list, size_t nodes, unsigned int want)
{
	memcpy(g_snapshot, g_pool, nodes * sizeof(t_list));
	const unsigned int got = ft_list_size(list);
	if (got != want)
	{
		fprintf(stderr, "  ft_list_size: got %u, want %u\n", got, want);
		return false;
	}
	if (memcmp(g_snapshot, g_pool, nodes * sizeof(t_list)) != 0)
	{
		fprintf(stderr, "  list modified by ft_list_size (%u nodes)\n", want);
		return false;
	}
	return true;
}

// TESTS
///////////////////////////////////////

static bool size_empty(void) { return size_is(NULL, 0, 0); }

static bool size_one(void) { return size_is(chain(1), 1, 1); }

static bool size_classic(void) { return size_is(chain(5), 5, 5); }

// NULL data is an element like any other: the walk follows next, not data.
static bool size_null_data(void)
{
	t_list *list = chain(4);
	for (size_t i = 0; i < 4; i++)
		g_pool[i].data = NULL;
	return size_is(list, 4, 4);
}

// data is never dereferenced: non-canonical pointers fault on any access.
static bool size_opaque_data(void)
{
	t_list *list = chain(6);
	for (size_t i = 0; i < 6; i++)
		g_pool[i].data = (void *)(uintptr_t)(0xdead000000000000ull | i);
	return size_is(list, 6, 6);
}

// Only the given list is counted: a list that starts in the middle of the
// pool, and the tail of a list.
static bool size_sublist(void)
{
	chain(10);
	return size_is(&g_pool[3], 10, 7) && size_is(&g_pool[9], 10, 1);
}

// Nodes linked from the end of the pool to its start (next points to lower
// addresses): the walk follows the pointers, it does not assume contiguity.
static bool size_backward_links(void)
{
	const size_t n = 1000;
	for (size_t i = 0; i < n; i++)
	{
		g_pool[i].data = NULL;
		g_pool[i].next = i ? &g_pool[i - 1] : NULL;
	}
	return size_is(&g_pool[n - 1], n, (unsigned int)n);
}

// Every length in [0, 1024].
static bool size_sweep(void)
{
	for (size_t n = 0; n <= 1024; n++)
		if (!size_is(chain(n), n, (unsigned int)n))
		{
			fprintf(stderr, "  first mismatch: length %zu\n", n);
			return false;
		}
	return true;
}

// Lengths around the 8/16-bit boundaries and well past 65535.
static bool size_big(void)
{
	static const size_t lens[] = {255,	 256,	257,   65535,
								  65536, 65537, 131072, BIG_LEN};

	for (size_t i = 0; i < sizeof(lens) / sizeof(*lens); i++)
		if (!size_is(chain(lens[i]), lens[i], (unsigned int)lens[i]))
			return false;
	return true;
}

// Each node is the last 16 bytes of its own guarded page: reading anything
// past a node (or before it) faults.
static bool size_page_guard(void)
{
	size_t page;
	char *pages[3];
	t_list *nodes[3];
	bool ok = true;

	for (size_t i = 0; i < 3; i++)
	{
		pages[i] = guarded_page(&page);
		ok = ok && pages[i];
	}
	if (ok)
	{
		for (size_t i = 0; i < 3; i++)
			nodes[i] = (t_list *)(pages[i] + page - sizeof(t_list));
		for (size_t i = 0; i < 3; i++)
		{
			nodes[i]->data = NULL;
			nodes[i]->next = i + 1 < 3 ? nodes[i + 1] : NULL;
		}
		ok = ft_list_size(nodes[0]) == 3 && ft_list_size(nodes[2]) == 1;
	}
	for (size_t i = 0; i < 3; i++)
		if (pages[i])
			release_page(pages[i], page);
	return ok;
}

// rbx, rbp and r12-r15 hold the same values after the call (System V ABI).
static bool size_callee_saved(void)
{
	t_list *list = chain(42);
	const uint64_t got = unit_checked_call((void (*)(void))ft_list_size,
										   (uint64_t)(uintptr_t)list, 0, 0, 0);

	if ((unsigned int)got != 42)
		fprintf(stderr, "  got %u, want 42\n", (unsigned int)got);
	return callee_saved_ok() && (unsigned int)got == 42;
}

int main(void)
{
	ASSERT("ft_list_size empty list", isolated(size_empty));
	ASSERT("ft_list_size one element", isolated(size_one));
	ASSERT("ft_list_size classic", isolated(size_classic));
	ASSERT("ft_list_size NULL data", isolated(size_null_data));
	ASSERT("ft_list_size data never dereferenced", isolated(size_opaque_data));
	ASSERT("ft_list_size sublist", isolated(size_sublist));
	ASSERT("ft_list_size follows next, not memory order",
		   isolated(size_backward_links));
	ASSERT("ft_list_size length sweep", isolated(size_sweep));
	ASSERT("ft_list_size long, counter width", isolated(size_big));
	ASSERT("ft_list_size no read outside the nodes", isolated(size_page_guard));
	ASSERT("ft_list_size callee-saved registers", isolated(size_callee_saved));
}
