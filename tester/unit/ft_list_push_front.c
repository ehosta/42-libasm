#define _DEFAULT_SOURCE
#include "../include/unit.h"
#include <errno.h>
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

extern void ft_list_push_front(t_list **begin_list, void *data);

#define BIG_LEN 100000

// Seconds before a test is killed: an endless loop shows up as a failure
// instead of hanging the tester.
#define TIMEOUT 10

// ALLOCATOR
///////////////////////////////////////
//
// This file defines malloc, free, calloc and realloc itself, so every
// allocation of the program (ft_list_push_front's included) comes from the
// arena below. That lets the tests:
// - count malloc calls and see the size asked for,
// - make malloc fail on demand,
// - fill new blocks with POISON (a field ft_list_push_front forgets to set
//   shows up instead of a lucky 0),
// - tell whether a pointer is a live block that malloc returned.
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

static size_t g_malloc_calls;
static size_t g_last_size;
static void *g_last_block;
static size_t g_free_calls;
static size_t g_bad_free;
static size_t g_double_free;
static bool g_fail;

// Number of calls to malloc/free made with a misaligned stack (rsp + 8 not
// a multiple of 16 at the call), counted by the assembly stubs.
uint64_t unit_misaligned;

void *unit_malloc(size_t size)
{
	const size_t rounded = (size + 15) & ~(size_t)15;

	g_malloc_calls++;
	g_last_size = size;
	g_last_block = NULL;
	if (g_fail || size > ARENA_SIZE ||
		rounded + sizeof(Header_t) > ARENA_SIZE - g_used)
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
	g_last_block = h + 1;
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

#define STUB_ENTRY(name, alias)                                                \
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

__asm__(".text\n" STUB_ENTRY("malloc", "__wrap_malloc") STUB_CALL(
	"unit_malloc") STUB_CLOBBER_RETURN STUB_ENTRY("free", "__wrap_free")
			STUB_CALL("unit_free") "	movabs $0xdeadbeefdeadbeef, %rax\n"
															  STUB_CLOBBER_RETURN);

static void spy_reset(void)
{
	g_malloc_calls = 0;
	g_last_size = 0;
	g_last_block = NULL;
	g_free_calls = 0;
	g_bad_free = 0;
	g_double_free = 0;
	g_fail = false;
	unit_misaligned = 0;
}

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

static int g_vals[BIG_LEN];

// A list of n nodes allocated here (not by ft_list_push_front), data[i] =
// &g_vals[base + i].
static t_list *make_list(size_t n, size_t base)
{
	t_list *head = NULL;

	for (size_t i = n; i-- > 0;)
	{
		t_list *node = unit_malloc(sizeof(t_list));
		if (node == NULL)
			return NULL;
		node->data = &g_vals[base + i];
		node->next = head;
		head = node;
	}
	return head;
}

// One call that must succeed: exactly one malloc of at least sizeof(t_list)
// bytes, the returned block becomes the new head, with data and next set.
static bool push_one(t_list **head, void *data)
{
	t_list *const old = *head;

	spy_reset();
	ft_list_push_front(head, data);
	const size_t calls = g_malloc_calls, asked = g_last_size;
	void *const block = g_last_block;
	t_list *const node = *head;
	bool ok = calls == 1 && asked >= sizeof(t_list) && node != NULL &&
			  node == block && is_live(node) && node != old;

	if (!ok)
	{
		fprintf(stderr,
				"  malloc calls=%zu size=%zu (want 1 call of >= %zu), "
				"head=%p, block malloc returned=%p\n",
				calls, asked, sizeof(t_list), (void *)node, block);
		return false;
	}
	if (node->data != data || node->next != old)
	{
		fprintf(stderr, "  new node: data=%p next=%p, want data=%p next=%p\n",
				node->data, (void *)node->next, data, (void *)old);
		return false;
	}
	if (g_bad_free || g_double_free || g_free_calls)
	{
		fprintf(stderr, "  unexpected free\n");
		return false;
	}
	return true;
}

// The list starting at head holds exactly g_vals[want[0]], ..., in order.
static bool list_is(const t_list *head, const size_t *want, size_t n)
{
	for (size_t i = 0; i < n; i++, head = head->next)
		if (head == NULL || head->data != &g_vals[want[i]])
		{
			fprintf(stderr, "  element %zu: %s\n", i,
					head ? "wrong data" : "list too short");
			return false;
		}
	if (head != NULL)
	{
		fprintf(stderr, "  list too long\n");
		return false;
	}
	return true;
}

// TESTS
///////////////////////////////////////

static bool push_empty(void)
{
	t_list *head = NULL;
	return push_one(&head, &g_vals[0]) && list_is(head, (size_t[]){0}, 1);
}

// Pushing on an existing list: the old nodes are kept as they were, after the
// new one.
static bool push_existing(void)
{
	t_list *head = make_list(3, 1);
	t_list *const old[3] = {head, head->next, head->next->next};

	if (!push_one(&head, &g_vals[0]) ||
		!list_is(head, (size_t[]){0, 1, 2, 3}, 4))
		return false;
	return head->next == old[0] && old[0]->next == old[1] &&
		   old[1]->next == old[2] && old[2]->next == NULL;
}

// NULL is a valid data.
static bool push_null_data(void)
{
	t_list *head = make_list(2, 0);
	return push_one(&head, NULL) && head->next->data == &g_vals[0];
}

// data is stored, never dereferenced: non-canonical pointers fault on access.
static bool push_opaque_data(void)
{
	t_list *head = NULL;
	return push_one(&head, (void *)(uintptr_t)0xdead000000000001ull) &&
		   push_one(&head, (void *)(uintptr_t)0xdead000000000002ull) &&
		   head->next->next == NULL;
}

// Same data twice: two distinct nodes.
static bool push_same_data(void)
{
	t_list *head = NULL;
	return push_one(&head, &g_vals[7]) && push_one(&head, &g_vals[7]) &&
		   list_is(head, (size_t[]){7, 7}, 2) && head != head->next;
}

// n pushes in a row give the data in reverse order, one malloc each.
static bool push_many_n(size_t n)
{
	t_list *head = NULL;

	for (size_t i = 0; i < n; i++)
		if (!push_one(&head, &g_vals[i]))
		{
			fprintf(stderr, "  push #%zu failed\n", i);
			return false;
		}
	const t_list *node = head;
	for (size_t i = n; i-- > 0; node = node->next)
		if (node == NULL || node->data != &g_vals[i])
		{
			fprintf(stderr, "  wrong element for push #%zu\n", i);
			return false;
		}
	return node == NULL;
}

static bool push_many(void) { return push_many_n(1000); }

static bool push_big(void) { return push_many_n(BIG_LEN); }

// malloc fails: the list is left exactly as it was, nothing is written
// through NULL, no crash.
static bool push_malloc_fails(void)
{
	t_list *empty = NULL;
	t_list *head = make_list(2, 0);
	t_list *const old = head;
	t_list snapshot[2] = {*head, *head->next};

	spy_reset();
	g_fail = true;
	ft_list_push_front(&empty, &g_vals[5]);
	ft_list_push_front(&head, &g_vals[5]);
	g_fail = false;
	const size_t calls = g_malloc_calls;
	if (empty != NULL || head != old || calls != 2)
	{
		fprintf(stderr, "  empty=%p head=%p (was %p), malloc calls=%zu\n",
				(void *)empty, (void *)head, (void *)old, calls);
		return false;
	}
	return memcmp(&snapshot[0], head, sizeof(t_list)) == 0 &&
		   memcmp(&snapshot[1], head->next, sizeof(t_list)) == 0;
}

// A failing call followed by succeeding ones.
static bool push_error_then_success(void)
{
	t_list *head = NULL;

	g_fail = true;
	ft_list_push_front(&head, &g_vals[0]);
	g_fail = false;
	return head == NULL && push_one(&head, &g_vals[1]) &&
		   push_one(&head, &g_vals[2]) && list_is(head, (size_t[]){2, 1}, 2);
}

// The nodes are the very blocks malloc returned: free accepts each of them.
static bool push_nodes_freeable(void)
{
	t_list *head = NULL;

	for (size_t i = 0; i < 10; i++)
		ft_list_push_front(&head, &g_vals[i]);
	spy_reset();
	while (head)
	{
		t_list *next = head->next;
		free(head);
		head = next;
	}
	if (g_free_calls != 10 || g_bad_free || g_double_free)
	{
		fprintf(stderr, "  free: %zu ok, %zu invalid, %zu double\n",
				g_free_calls, g_bad_free, g_double_free);
		return false;
	}
	return true;
}

// malloc is called with a 16-byte aligned stack, and nothing is assumed of
// the caller-saved registers after it returns (the stub clobbers them);
// rbx, rbp and r12-r15 are given back.
static bool push_abi(void)
{
	t_list *head = make_list(1, 1);

	spy_reset();
	unit_checked_call((void (*)(void))ft_list_push_front,
					  (uint64_t)(uintptr_t)&head,
					  (uint64_t)(uintptr_t)&g_vals[0], 0, 0);
	const uint64_t misaligned = unit_misaligned;
	if (misaligned)
		fprintf(stderr, "  malloc called with a misaligned stack\n");
	return callee_saved_ok() && !misaligned &&
		   list_is(head, (size_t[]){0, 1}, 2);
}

int main(void)
{
	ASSERT("ft_list_push_front empty list", isolated(push_empty));
	ASSERT("ft_list_push_front existing list", isolated(push_existing));
	ASSERT("ft_list_push_front NULL data", isolated(push_null_data));
	ASSERT("ft_list_push_front data never dereferenced",
		   isolated(push_opaque_data));
	ASSERT("ft_list_push_front same data twice", isolated(push_same_data));
	ASSERT("ft_list_push_front many pushes, order", isolated(push_many));
	ASSERT("ft_list_push_front long list", isolated(push_big));
	ASSERT("ft_list_push_front malloc fails", isolated(push_malloc_fails));
	ASSERT("ft_list_push_front error then success",
		   isolated(push_error_then_success));
	ASSERT("ft_list_push_front nodes come from malloc",
		   isolated(push_nodes_freeable));
	ASSERT("ft_list_push_front stack alignment and registers",
		   isolated(push_abi));
}
