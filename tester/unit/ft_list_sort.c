#define _DEFAULT_SOURCE
#include "../include/unit.h"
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
// cmp(list_ptr->data, list_other_ptr->data), so it is declared with that
// prototype here.
extern void ft_list_sort(t_list **begin_list, int (*cmp)(void *, void *));

#define MAX_NODES 5000

// Seconds before a test is killed: a sort that never ends (swapping equal
// elements forever, a cycle in the list...) shows up as a failure instead of
// hanging the tester.
#define TIMEOUT 20

typedef int (*Cmp_t)(void *, void *);

// Nodes, and the ints their data points to: data is always &g_vals[i].
static t_list g_pool[MAX_NODES];
static int g_vals[MAX_NODES];
static int g_vals_copy[MAX_NODES];
static bool g_seen_node[MAX_NODES];
static bool g_seen_data[MAX_NODES];
static size_t g_len;

static size_t g_cmp_calls;
static size_t g_cmp_bad_args;

// Pointer p is &g_vals[i] for some i < g_len.
static bool is_val(const void *p)
{
	const uintptr_t a = (uintptr_t)p, start = (uintptr_t)g_vals;
	return a >= start && a < start + g_len * sizeof(int) &&
		   (a - start) % sizeof(int) == 0;
}

// COMPARISONS
///////////////////////////////////////

// Compares the ints a and b point to. Records a call with anything but the
// data of the list being sorted.
int cmp_spy(void *a, void *b)
{
	g_cmp_calls++;
	if (!is_val(a) || !is_val(b))
	{
		g_cmp_bad_args++;
		return 0;
	}
	const int x = *(int *)a, y = *(int *)b;
	return (x > y) - (x < y);
}

// Only the sign of cmp means anything: huge values, and values whose low
// byte is 0 (an implementation that tests al sees "equal").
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

// Descending order through the comparison: the list ends up with the
// biggest first.
static int cmp_reverse(void *a, void *b) { return cmp_spy(b, a); }

static int cmp_str(void *a, void *b) { return strcmp(a, b); }

// unit_dirty_cmp is cmp_spy behind an assembly stub that:
// - counts calls made with a misaligned stack (rsp + 8 not a multiple of 16),
// - returns the int in eax with garbage in the upper half of rax: a negative
//   result looks positive in rax, a zero or positive one looks negative and
//   non-zero (only eax is the return value of an int function),
// - clobbers every other caller-saved register (rcx, rdx, rsi, rdi, r8-r11)
//   as any C function may.
uint64_t unit_misaligned;
int unit_dirty_cmp(void *a, void *b);
__asm__(".text\n"
		".globl unit_dirty_cmp\n"
		".type unit_dirty_cmp, @function\n"
		"unit_dirty_cmp:\n"
		"	mov %rsp, %rax\n"
		"	and $15, %eax\n"
		"	cmp $8, %eax\n"
		"	je 1f\n"
		"	incq unit_misaligned(%rip)\n"
		"1:	push %rbp\n"
		"	mov %rsp, %rbp\n"
		"	and $-16, %rsp\n"
		"	call cmp_spy\n"
		"	mov %rbp, %rsp\n"
		"	pop %rbp\n"
		"	mov %eax, %eax\n"
		"	test %eax, %eax\n"
		"	js 1f\n"
		"	movabs $0x8000000100000000, %rcx\n"
		"	or %rcx, %rax\n"
		"1:	movabs $0xdeadbeefdeadbeef, %rcx\n"
		"	mov %rcx, %rdx\n"
		"	mov %rcx, %rsi\n"
		"	mov %rcx, %rdi\n"
		"	mov %rcx, %r8\n"
		"	mov %rcx, %r9\n"
		"	mov %rcx, %r10\n"
		"	mov %rcx, %r11\n"
		"	ret\n"
		".size unit_dirty_cmp, .-unit_dirty_cmp\n");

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

// Builds the list vals[0], ..., vals[n - 1] out of g_pool.
static t_list *build(const int *vals, size_t n)
{
	g_len = n;
	for (size_t i = 0; i < n; i++)
	{
		g_vals[i] = vals[i];
		g_vals_copy[i] = vals[i];
		g_pool[i].data = &g_vals[i];
		g_pool[i].next = i + 1 < n ? &g_pool[i + 1] : NULL;
	}
	g_cmp_calls = 0;
	g_cmp_bad_args = 0;
	unit_misaligned = 0;
	return n ? &g_pool[0] : NULL;
}

static void print_list(const int *vals, size_t n)
{
	fprintf(stderr, "  input:");
	for (size_t i = 0; i < n && i < 16; i++)
		fprintf(stderr, " %d", vals[i]);
	fprintf(stderr, n > 16 ? " ...\n" : "\n");
}

// After the sort, the list holds:
// - exactly the n nodes of the pool, each once, then NULL (no node lost,
//   duplicated or leaked into a cycle),
// - exactly the n data pointers, each once (nodes may be relinked or their
//   data swapped, both are fine),
// - in ascending order (descending when reverse),
// and the ints themselves were not touched.
static bool sorted_ok(const t_list *head, size_t n, bool reverse)
{
	const int *prev = NULL;

	if (g_cmp_bad_args)
	{
		fprintf(stderr, "  cmp called %zu times with something else than"
						" the data of two elements\n",
				g_cmp_bad_args);
		return false;
	}
	memset(g_seen_node, 0, n * sizeof(bool));
	memset(g_seen_data, 0, n * sizeof(bool));
	for (size_t k = 0; k < n; k++, head = head->next)
	{
		const uintptr_t a = (uintptr_t)head, start = (uintptr_t)g_pool;
		if (head == NULL || a < start || a >= start + n * sizeof(t_list) ||
			(a - start) % sizeof(t_list) != 0)
		{
			fprintf(stderr, "  element %zu: %s\n", k,
					head ? "not one of the list's nodes" : "list too short");
			return false;
		}
		const size_t node = (a - start) / sizeof(t_list);
		if (g_seen_node[node] || !is_val(head->data))
		{
			fprintf(stderr, "  element %zu: %s\n", k,
					g_seen_node[node] ? "node seen twice (cycle?)"
									  : "data is not one of the list's data");
			return false;
		}
		g_seen_node[node] = true;
		const size_t data = (size_t)((int *)head->data - g_vals);
		if (g_seen_data[data])
		{
			fprintf(stderr, "  element %zu: data seen twice\n", k);
			return false;
		}
		g_seen_data[data] = true;
		const int *cur = head->data;
		if (prev && (reverse ? *prev < *cur : *prev > *cur))
		{
			fprintf(stderr, "  not sorted at element %zu: %d then %d\n", k,
					*prev, *cur);
			return false;
		}
		prev = cur;
	}
	if (head != NULL)
	{
		fprintf(stderr, "  list too long (last next is not NULL)\n");
		return false;
	}
	if (memcmp(g_vals, g_vals_copy, n * sizeof(int)) != 0)
	{
		fprintf(stderr, "  the data itself was modified\n");
		return false;
	}
	return true;
}

static bool sorts_with(const int *vals, size_t n, Cmp_t cmp, bool reverse)
{
	t_list *head = build(vals, n);

	ft_list_sort(&head, cmp);
	if (!sorted_ok(head, n, reverse))
	{
		print_list(vals, n);
		return false;
	}
	if (unit_misaligned)
	{
		fprintf(stderr, "  cmp called with a misaligned stack\n");
		return false;
	}
	return true;
}

static bool sorts(const int *vals, size_t n)
{
	return sorts_with(vals, n, cmp_spy, false);
}

// Next permutation of p[0..n) in lexicographic order; false after the last.
static bool next_permutation(int *p, size_t n)
{
	if (n < 2)
		return false;
	size_t i = n - 1;
	while (i > 0 && p[i - 1] >= p[i])
		i--;
	if (i == 0)
		return false;
	size_t j = n - 1;
	while (p[j] <= p[i - 1])
		j--;
	int tmp = p[i - 1];
	p[i - 1] = p[j];
	p[j] = tmp;
	for (size_t a = i, b = n - 1; a < b; a++, b--)
	{
		tmp = p[a];
		p[a] = p[b];
		p[b] = tmp;
	}
	return true;
}

static uint32_t g_seed = 42;

static uint32_t lcg(void)
{
	g_seed = g_seed * 1664525u + 1013904223u;
	return g_seed >> 8;
}

// TESTS
///////////////////////////////////////

// Empty list: stays NULL, cmp is never called.
static bool sort_empty(void)
{
	t_list *head = build(NULL, 0);

	ft_list_sort(&head, cmp_spy);
	if (head != NULL || g_cmp_calls != 0)
	{
		fprintf(stderr, "  head=%p cmp calls=%zu, want NULL and 0\n",
				(void *)head, g_cmp_calls);
		return false;
	}
	return true;
}

static bool sort_one(void)
{
	t_list *head = build((int[]){42}, 1);

	ft_list_sort(&head, cmp_spy);
	return head == &g_pool[0] && head->data == &g_vals[0] &&
		   head->next == NULL;
}

static bool sort_two(void)
{
	return sorts((int[]){1, 2}, 2) && sorts((int[]){2, 1}, 2) &&
		   sorts((int[]){7, 7}, 2);
}

static bool sort_classic(void)
{
	return sorts((int[]){5, 4, 1, 3, 2}, 5) &&
		   sorts((int[]){3, -1, 4, -1, 5, -9, 2, 6}, 8);
}

static bool sort_sorted(void)
{
	return sorts((int[]){1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, 10);
}

static bool sort_reversed(void)
{
	return sorts((int[]){10, 9, 8, 7, 6, 5, 4, 3, 2, 1}, 10);
}

// Equal elements must not be swapped forever.
static bool sort_all_equal(void)
{
	return sorts((int[]){4, 4, 4, 4, 4, 4, 4}, 7);
}

static bool sort_duplicates(void)
{
	return sorts((int[]){3, 1, 3, 2, 1, 3, 2, 2, 1}, 9) &&
		   sorts((int[]){INT_MAX, INT_MIN, 0, INT_MAX, -1, INT_MIN, 1}, 7);
}

// Smallest last, biggest first, extremes of int.
static bool sort_extremes(void)
{
	return sorts((int[]){0, 5, 9, 2, INT_MIN}, 5) &&
		   sorts((int[]){INT_MAX, 5, 9, 2, 0}, 5);
}

// The order is cmp's, not the data's: a reversed comparison sorts the list
// in descending order.
static bool sort_custom_order(void)
{
	return sorts_with((int[]){5, 4, 1, 3, 2, 8, 6, 7}, 8, cmp_reverse, true);
}

// Only the sign of cmp matters: INT_MAX / INT_MIN, and values whose low
// byte is 0 (0x100 / -0x100).
static bool sort_cmp_values(void)
{
	static const int vals[] = {9, 1, 8, 2, 7, 3, 6, 4, 5, 5, 0};
	const size_t n = sizeof(vals) / sizeof(*vals);

	return sorts_with(vals, n, cmp_huge, false) &&
		   sorts_with(vals, n, cmp_low_byte_zero, false);
}

// Every permutation of 1..n for n <= 7 (5913 lists).
static bool sort_permutations(void)
{
	int p[7];

	for (size_t n = 1; n <= 7; n++)
	{
		for (size_t i = 0; i < n; i++)
			p[i] = (int)i + 1;
		do
		{
			if (!sorts(p, n))
				return false;
		} while (next_permutation(p, n));
	}
	return true;
}

// Every list of length <= 7 over {0, 1, 2} (3279 lists): every way to place
// duplicates.
static bool sort_all_words(void)
{
	int w[7];

	for (size_t n = 1; n <= 7; n++)
	{
		size_t total = 1;
		for (size_t i = 0; i < n; i++)
			total *= 3;
		for (size_t code = 0; code < total; code++)
		{
			size_t c = code;
			for (size_t i = 0; i < n; i++, c /= 3)
				w[i] = (int)(c % 3);
			if (!sorts(w, n))
				return false;
		}
	}
	return true;
}

// Strings, compared with strcmp: the use the subject gives as an example.
static bool sort_strings(void)
{
	static char *words[] = {"pear",	 "apple", "fig", "", "banana", "apple",
							"\xff",	 "Zebra", "a",	 "ab", "\x01", "cherry"};
	const size_t n = sizeof(words) / sizeof(*words);
	t_list nodes[sizeof(words) / sizeof(*words)];
	t_list *head = &nodes[0];

	for (size_t i = 0; i < n; i++)
	{
		nodes[i].data = words[i];
		nodes[i].next = i + 1 < n ? &nodes[i + 1] : NULL;
	}
	ft_list_sort(&head, cmp_str);
	size_t count = 0;
	for (const t_list *node = head; node; node = node->next, count++)
	{
		if (count >= n)
		{
			fprintf(stderr, "  list too long\n");
			return false;
		}
		if (node->next && strcmp(node->data, node->next->data) > 0)
		{
			fprintf(stderr, "  not sorted: \"%s\" then \"%s\"\n",
					(char *)node->data, (char *)node->next->data);
			return false;
		}
	}
	if (count != n)
		fprintf(stderr, "  %zu elements, want %zu\n", count, n);
	return count == n;
}

// cmp behind a stub that clobbers every caller-saved register, puts garbage
// in the upper half of rax and checks the stack alignment at each call.
static bool sort_dirty_cmp(void)
{
	static const int vals[] = {9, -1, 8, 2, 0, 7, 3, 6, 4, 5, 5, -7, 0};
	const size_t n = sizeof(vals) / sizeof(*vals);
	int p[6] = {1, 2, 3, 4, 5, 6};

	if (!sorts_with(vals, n, unit_dirty_cmp, false))
		return false;
	do
	{
		if (!sorts_with(p, 6, unit_dirty_cmp, false))
			return false;
	} while (next_permutation(p, 6));
	return true;
}

// Random lists up to MAX_NODES elements, with and without duplicates.
static bool sort_random(void)
{
	static int vals[MAX_NODES];
	static const size_t lens[] = {16, 100, 257, 1000, MAX_NODES};

	for (size_t l = 0; l < sizeof(lens) / sizeof(*lens); l++)
		for (int dups = 0; dups < 2; dups++)
		{
			for (size_t i = 0; i < lens[l]; i++)
				vals[i] = dups ? (int)(lcg() % 50) - 25 : (int)lcg() - (1 << 23);
			if (!sorts_with(vals, lens[l], unit_dirty_cmp, false))
				return false;
		}
	return true;
}

// rbx, rbp and r12-r15 hold the same values after the call (System V ABI).
static bool sort_callee_saved(void)
{
	t_list *head = build((int[]){3, 1, 2, 5, 4}, 5);

	unit_checked_call((void (*)(void))ft_list_sort, (uint64_t)(uintptr_t)&head,
					  (uint64_t)(uintptr_t)cmp_spy, 0, 0);
	return callee_saved_ok() && sorted_ok(head, 5, false);
}

int main(void)
{
	ASSERT("ft_list_sort empty list", isolated(sort_empty));
	ASSERT("ft_list_sort one element", isolated(sort_one));
	ASSERT("ft_list_sort two elements", isolated(sort_two));
	ASSERT("ft_list_sort classic", isolated(sort_classic));
	ASSERT("ft_list_sort already sorted", isolated(sort_sorted));
	ASSERT("ft_list_sort reversed", isolated(sort_reversed));
	ASSERT("ft_list_sort all equal", isolated(sort_all_equal));
	ASSERT("ft_list_sort duplicates", isolated(sort_duplicates));
	ASSERT("ft_list_sort extremes", isolated(sort_extremes));
	ASSERT("ft_list_sort order comes from cmp", isolated(sort_custom_order));
	ASSERT("ft_list_sort only the sign of cmp", isolated(sort_cmp_values));
	ASSERT("ft_list_sort every permutation (n <= 7)",
		   isolated(sort_permutations));
	ASSERT("ft_list_sort every duplicate pattern (n <= 7)",
		   isolated(sort_all_words));
	ASSERT("ft_list_sort strings with strcmp", isolated(sort_strings));
	ASSERT("ft_list_sort cmp clobbers registers", isolated(sort_dirty_cmp));
	ASSERT("ft_list_sort random, long", isolated(sort_random));
	ASSERT("ft_list_sort callee-saved registers", isolated(sort_callee_saved));
}
