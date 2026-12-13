#define _DEFAULT_SOURCE
#include "../include/unit.h"
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

// Subject: behaves like memchr (man 3 memchr), comparing several bytes at
// once, and never reading past the n bytes of s into another page.
// What these tests can not check: that the comparison really is parallel.
// That is for the defense, in the .s source.
extern void *ft_simd_memchr(const void *s, int c, size_t n);

#define BIG_LEN (((size_t)1 << 20) + 3)

// Seconds before a test is killed: an endless loop shows up as a failure
// instead of hanging the tester.
#define TIMEOUT 20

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
static unsigned char *guarded_page(size_t *page)
{
	*page = (size_t)sysconf(_SC_PAGESIZE);
	unsigned char *map = mmap(NULL, *page * 3, PROT_READ | PROT_WRITE,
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

static void release_page(unsigned char *mid, size_t page)
{
	munmap(mid - page, page * 3);
}

// Expected result, from the definition: the first i < n with
// s[i] == (unsigned char)c, or NULL.
static const void *expected(const unsigned char *s, int c, size_t n)
{
	for (size_t i = 0; i < n; i++)
		if (s[i] == (unsigned char)c)
			return s + i;
	return NULL;
}

static bool chr_is(const void *s, int c, size_t n, const void *want)
{
	const void *got = ft_simd_memchr(s, c, n);
	if (got == want)
		return true;
	fprintf(stderr, "  ft_simd_memchr(s, %#x, %zu): got ", c, n);
	if (got)
		fprintf(stderr, "s + %td", (const char *)got - (const char *)s);
	else
		fprintf(stderr, "NULL");
	if (want)
		fprintf(stderr, ", want s + %td\n",
				(const char *)want - (const char *)s);
	else
		fprintf(stderr, ", want NULL\n");
	return false;
}

static bool chr_ok(const void *s, int c, size_t n)
{
	return chr_is(s, c, n, expected(s, c, n));
}

static uint32_t g_seed = 42;

static uint32_t lcg(void)
{
	g_seed = g_seed * 1664525u + 1013904223u;
	return g_seed >> 8;
}

// TESTS
///////////////////////////////////////

static bool chr_classic(void)
{
	const char *s = "Hello, world!";
	return chr_is(s, 'o', 13, s + 4) && chr_is(s, 'H', 13, s) &&
		   chr_is(s, '!', 13, s + 12) && chr_is(s, 'z', 13, NULL);
}

// n == 0: nothing is searched, even when s[0] is c.
static bool chr_zero_length(void)
{
	const char *s = "abc";
	return chr_is(s, 'a', 0, NULL) && chr_is(s, 0, 0, NULL);
}

// Only the first n bytes count: c right at s[n] is not found, at s[n - 1]
// it is.
static bool chr_only_n_bytes(void)
{
	const char *s = "abcdefghijklmnopqrstuvwxyz0123456789";
	return chr_is(s, 'f', 5, NULL) && chr_is(s, 'f', 6, s + 5) &&
		   chr_is(s, '9', 35, NULL) && chr_is(s, '9', 36, s + 35) &&
		   chr_is(s, 'q', 16, NULL) && chr_is(s, 'q', 17, s + 16);
}

// The first occurrence, not any other one.
static bool chr_first_occurrence(void)
{
	static unsigned char buf[300];

	memset(buf, 'x', sizeof(buf));
	for (size_t i = 0; i < sizeof(buf); i++)
		if (!chr_is(buf, 'x', sizeof(buf) - i, buf))
			return false;
	memset(buf, '.', sizeof(buf));
	buf[17] = buf[18] = buf[40] = buf[299] = 'x';
	return chr_is(buf, 'x', 300, buf + 17) &&
		   chr_is(buf + 18, 'x', 282, buf + 18) &&
		   chr_is(buf + 19, 'x', 281, buf + 40);
}

// c is converted to unsigned char: only its low byte counts.
static bool chr_c_conversion(void)
{
	const unsigned char s[] = {'a', 0x80, 0xff, 0x00, 'z'};
	return chr_is(s, 'a' + 256, 5, s) && chr_is(s, -1, 5, s + 2) &&
		   chr_is(s, -128, 5, s + 1) && chr_is(s, 0x180, 5, s + 1) &&
		   chr_is(s, INT_MIN, 5, s + 3) && chr_is(s, 0x7fffff00 | 'z', 5, s + 4) &&
		   chr_is(s, 0x100, 5, s + 3);
}

// A nul byte is a byte like any other: it can be searched, and the search
// does not stop at it.
static bool chr_nul_bytes(void)
{
	static const unsigned char s[40] = {[0] = 'a', [33] = 'b', [35] = 0};
	return chr_is(s, 0, 40, s + 1) && chr_is(s, 'b', 40, s + 33) &&
		   chr_is(s + 34, 0, 6, s + 34);
}

// Every byte value: found at its place in 0..255, not found once removed.
// Signed compares or a broadcast of the wrong byte show up here.
static bool chr_all_bytes(void)
{
	unsigned char buf[256];

	for (int i = 0; i < 256; i++)
		buf[i] = (unsigned char)i;
	for (int c = 0; c < 256; c++)
		if (!chr_is(buf, c, 256, buf + c))
			return false;
	for (int c = 0; c < 256; c++)
	{
		// c's slot now holds c ^ 0x80: that value twice, c nowhere.
		buf[c] = (unsigned char)(c ^ 0x80);
		const bool ok = chr_is(buf, c, 256, NULL);
		buf[c] = (unsigned char)c;
		if (!ok)
			return false;
	}
	return true;
}

// Bytes that differ from c by one bit only (c ^ 1, c ^ 0x80...) are not c.
static bool chr_near_misses(void)
{
	unsigned char buf[96];

	for (int c = 0; c < 256; c++)
	{
		for (size_t i = 0; i < sizeof(buf); i++)
			buf[i] = (unsigned char)(c ^ (1 << (i % 8)));
		if (!chr_is(buf, c, sizeof(buf), NULL))
			return false;
		buf[77] = (unsigned char)c;
		if (!chr_is(buf, c, sizeof(buf), buf + 77))
			return false;
	}
	return true;
}

// Every length in [0, 160] at every alignment in [0, 63], with c at every
// position, or nowhere; each time c (and decoys) also sit right after the n
// bytes, where they must not be seen.
static bool chr_sweep(void)
{
	static unsigned char buf[64 + 160 + 64] __attribute__((aligned(64)));

	for (size_t off = 0; off < 64; off++)
		for (size_t len = 0; len <= 160; len++)
		{
			unsigned char *s = buf + off;

			memset(buf, '.', sizeof(buf));
			memset(s + len, 'c', 64);
			if (!chr_is(s, 'c', len, NULL))
			{
				fprintf(stderr, "  first mismatch: off=%zu len=%zu, absent\n",
						off, len);
				return false;
			}
			for (size_t p = 0; p < len; p++)
			{
				s[p] = 'c';
				const bool ok = chr_is(s, 'c', len, s + p);
				s[p] = '.';
				if (!ok)
				{
					fprintf(stderr, "  first mismatch: off=%zu len=%zu pos=%zu\n",
							off, len, p);
					return false;
				}
			}
		}
	return true;
}

// Agrees with the definition on random buffers over a small alphabet.
static bool chr_random(void)
{
	static unsigned char buf[4096 + 64];

	for (int round = 0; round < 3000; round++)
	{
		const size_t off = lcg() % 64, len = lcg() % 4096;
		const int alphabet = 2 + (int)(lcg() % 254);
		for (size_t i = 0; i < len; i++)
			buf[off + i] = (unsigned char)(lcg() % (uint32_t)alphabet);
		const int c = (int)(lcg() % 300) - 22;
		if (!chr_ok(buf + off, c, len))
			return false;
	}
	return true;
}

// The buffer is left as it was.
static bool chr_no_write(void)
{
	unsigned char buf[200], copy[200];

	for (size_t i = 0; i < sizeof(buf); i++)
		buf[i] = (unsigned char)(i * 7);
	memcpy(copy, buf, sizeof(buf));
	for (int c = 0; c < 256; c++)
		ft_simd_memchr(buf + 3, c, sizeof(buf) - 3);
	return memcmp(buf, copy, sizeof(buf)) == 0;
}

// 1 MB buffers: c around the 8/16-bit boundaries, at the very end, or
// absent. Catches a length or an index kept in a narrow register.
static bool chr_big(void)
{
	static const size_t at[] = {255,   256,	  257,		 65535,
								65536, 65537, BIG_LEN - 1};
	unsigned char *buf = malloc(BIG_LEN);
	bool ok = buf != NULL;

	if (ok)
	{
		memset(buf, 'a', BIG_LEN);
		ok = chr_is(buf, 'b', BIG_LEN, NULL);
		for (size_t i = 0; ok && i < sizeof(at) / sizeof(*at); i++)
		{
			buf[at[i]] = 'b';
			ok = chr_is(buf, 'b', BIG_LEN, buf + at[i]) &&
				 chr_is(buf + 1, 'b', BIG_LEN - 1, buf + at[i]) &&
				 chr_is(buf, 'b', at[i], NULL);
			buf[at[i]] = 'a';
		}
	}
	free(buf);
	return ok;
}

// n wider than 32 bits, with c found early: a length truncated to 32 bits
// (2^32 + 1 -> 1) misses it. Searching stops at the first match (C23
// memchr), so the n bytes need not all exist.
static bool chr_wide_n(void)
{
	static unsigned char buf[4096];

	memset(buf, '.', sizeof(buf));
	buf[100] = 'c';
	return chr_is(buf, 'c', ((size_t)1 << 32) + 1, buf + 100) &&
		   chr_is(buf, 'c', ((size_t)1 << 32) + 50, buf + 100) &&
		   chr_is(buf, 'c', (size_t)1 << 40, buf + 100);
}

// n so big that s + n wraps around: an end pointer computed as s + n is
// smaller than s. c is found early.
static bool chr_huge_n(void)
{
	static unsigned char buf[4096];

	memset(buf, '.', sizeof(buf));
	buf[3] = 'c';
	buf[1000] = 'd';
	return chr_is(buf, 'c', SIZE_MAX, buf + 3) &&
		   chr_is(buf + 1, 'd', SIZE_MAX - 5, buf + 1000);
}

// Buffers ending on the last byte of a page, or starting on its first byte,
// next to unmapped pages: c absent, at the last byte, at the first byte.
// Reading a whole aligned block around s is fine, reading into the next or
// previous page faults.
static bool chr_page_guard(void)
{
	size_t page;
	unsigned char *mid = guarded_page(&page);
	bool ok = mid != NULL;

	if (ok)
		memset(mid, '.', page);
	for (size_t len = 0; ok && len <= 300; len++)
	{
		unsigned char *end = mid + page - len;

		ok = chr_is(end, 'c', len, NULL) && chr_is(mid, 'c', len, NULL);
		if (ok && len)
		{
			end[len - 1] = 'c';
			mid[len - 1] = 'c';
			ok = chr_is(end, 'c', len, end + len - 1) &&
				 chr_is(mid, 'c', len, mid + len - 1);
			end[len - 1] = '.';
			mid[len - 1] = '.';
			end[0] = 'c';
			ok = ok && chr_is(end, 'c', len, end);
			end[0] = '.';
		}
		if (!ok)
			fprintf(stderr, "  first mismatch: len=%zu\n", len);
	}
	// The whole page.
	if (ok)
		ok = chr_is(mid, 'c', page, NULL) && chr_is(mid + 1, 'c', page - 1, NULL);
	if (mid)
		release_page(mid, page);
	return ok;
}

// rbx, rbp and r12-r15 hold the same values after the call (System V ABI).
static bool chr_callee_saved(void)
{
	static const char s[] = "0123456789abcdef0123456789ABCDEF-target-here";
	const uint64_t got =
		unit_checked_call((void (*)(void))ft_simd_memchr,
						  (uint64_t)(uintptr_t)s, 't', sizeof(s), 0);

	if (got != (uint64_t)(uintptr_t)(s + 33))
		fprintf(stderr, "  wrong result\n");
	return callee_saved_ok() && got == (uint64_t)(uintptr_t)(s + 33);
}

int main(void)
{
	ASSERT("ft_simd_memchr classic", isolated(chr_classic));
	ASSERT("ft_simd_memchr n is 0", isolated(chr_zero_length));
	ASSERT("ft_simd_memchr only the first n bytes", isolated(chr_only_n_bytes));
	ASSERT("ft_simd_memchr first occurrence", isolated(chr_first_occurrence));
	ASSERT("ft_simd_memchr c as unsigned char", isolated(chr_c_conversion));
	ASSERT("ft_simd_memchr nul bytes", isolated(chr_nul_bytes));
	ASSERT("ft_simd_memchr all byte values", isolated(chr_all_bytes));
	ASSERT("ft_simd_memchr one bit off is not a match",
		   isolated(chr_near_misses));
	ASSERT("ft_simd_memchr length/alignment/position sweep",
		   isolated(chr_sweep));
	ASSERT("ft_simd_memchr random buffers", isolated(chr_random));
	ASSERT("ft_simd_memchr buffer unchanged", isolated(chr_no_write));
	ASSERT("ft_simd_memchr long, length width", isolated(chr_big));
	ASSERT("ft_simd_memchr n wider than 32 bits", isolated(chr_wide_n));
	ASSERT("ft_simd_memchr s + n wraps around", isolated(chr_huge_n));
	ASSERT("ft_simd_memchr no read outside the page",
		   isolated(chr_page_guard));
	ASSERT("ft_simd_memchr callee-saved registers",
		   isolated(chr_callee_saved));
}
