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

// Subject: converts the initial portion of str, written in base, to an int.
// It behaves like ft_atoi (the piscine one: leading whitespace, then any
// number of '+' and '-', an odd number of '-' making the result negative),
// except for the base. It returns 0 when an argument is invalid. The subject
// gives examples, not a full list: a base of fewer than 2 characters, with a
// duplicate character, or with a '+', '-' or whitespace in it. A NULL str or
// base is an invalid argument too.
// Whitespace here is what isspace accepts in the C locale: ' ', \t, \n, \v,
// \f, \r. Overflow past an int is undefined and not tested.
extern int ft_atoi_base(char *str, char *base);

// Seconds before a test is killed: an endless loop shows up as a failure
// instead of hanging the tester.
#define TIMEOUT 10

#define DEC "0123456789"
#define HEX "0123456789abcdef"
#define WHITESPACE " \t\n\v\f\r"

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

// Prints s with non-printable bytes escaped.
static void print_escaped(const char *s)
{
	for (const unsigned char *p = (const unsigned char *)s; *p; p++)
		if (*p >= 0x20 && *p < 0x7f && *p != '"' && *p != '\\')
			fputc(*p, stderr);
		else
			fprintf(stderr, "\\x%02x", *p);
}

// ft_atoi_base(str, base) == want, and neither string was modified (both are
// passed as copies, compared afterwards).
static bool atoi_is(const char *str, const char *base, int want)
{
	static char s[1 << 17];
	static char b[512];

	strcpy(s, str);
	strcpy(b, base);
	const int got = ft_atoi_base(s, b);
	if (got == want && strcmp(s, str) == 0 && strcmp(b, base) == 0)
		return true;
	fprintf(stderr, "  ft_atoi_base(\"");
	print_escaped(str);
	fprintf(stderr, "\", \"");
	print_escaped(base);
	if (got != want)
		fprintf(stderr, "\"): got %d, want %d\n", got, want);
	else
		fprintf(stderr, "\"): an argument was modified\n");
	return false;
}

// Writes n in base (length len), most significant digit first, after prefix.
static void encode(char *out, const char *prefix, long long n,
				   const char *base)
{
	const long long len = (long long)strlen(base);
	char digits[80];
	size_t k = 0;
	unsigned long long u = n < 0 ? 0ull - (unsigned long long)n
								 : (unsigned long long)n;

	do
	{
		digits[k++] = base[u % (unsigned long long)len];
		u /= (unsigned long long)len;
	} while (u);
	strcpy(out, prefix);
	out += strlen(prefix);
	if (n < 0)
		*out++ = '-';
	while (k)
		*out++ = digits[--k];
	*out = 0;
}

// n written in base, read back by ft_atoi_base. Also with leading
// whitespace, an explicit '+' for positives, and trailing junk.
static bool round_trip(long long n, const char *base)
{
	char buf[128];

	encode(buf, "", n, base);
	if (!atoi_is(buf, base, (int)n))
		return false;
	encode(buf, " \t\n\v\f\r", n, base);
	if (!atoi_is(buf, base, (int)n))
		return false;
	if (n >= 0)
	{
		encode(buf, "+", n, base);
		if (!atoi_is(buf, base, (int)n))
			return false;
	}
	encode(buf, "  ", n, base);
	strcat(buf, "-+ \x01");
	return atoi_is(buf, base, (int)n);
}

static uint32_t g_seed = 42;

static uint32_t lcg(void)
{
	g_seed = g_seed * 1664525u + 1013904223u;
	return g_seed;
}

// Round trips over: -1000..1000, the int limits, every power of the base
// that fits, and random ints.
static bool round_trips(const char *base)
{
	const long long len = (long long)strlen(base);
	static const long long limits[] = {INT_MAX, INT_MAX - 1, INT_MIN,
									   INT_MIN + 1};

	for (long long n = -1000; n <= 1000; n++)
		if (!round_trip(n, base))
			return false;
	for (size_t i = 0; i < sizeof(limits) / sizeof(*limits); i++)
		if (!round_trip(limits[i], base))
			return false;
	for (long long p = len; p <= INT_MAX; p *= len)
		if (!round_trip(p, base) || !round_trip(-p, base) ||
			!round_trip(p - 1, base) || !round_trip(-(p - 1), base))
			return false;
	for (int i = 0; i < 300; i++)
		if (!round_trip((int32_t)lcg(), base))
			return false;
	return true;
}

// A string that would give a non-zero value if base were accepted: one
// character of base that is not a sign, a whitespace, or its first digit.
static void witness(char *out, const char *base)
{
	const size_t len = strlen(base);

	out[0] = '?';
	out[1] = 0;
	for (size_t k = len; k-- > 1;)
	{
		const char c = base[k];
		if (c != '+' && c != '-' && !strchr(WHITESPACE, c) && c != base[0])
		{
			out[0] = c;
			return;
		}
	}
}

// base is invalid: 0, whatever str is.
static bool rejected(const char *base)
{
	char w[2];

	witness(w, base);
	return atoi_is(w, base, 0) && atoi_is("1", base, 0) &&
		   atoi_is("  -1", base, 0);
}

// TESTS
///////////////////////////////////////

static bool atoi_classic(void)
{
	return atoi_is("42", DEC, 42) && atoi_is("-42", DEC, -42) &&
		   atoi_is("0", DEC, 0) && atoi_is("+42", DEC, 42) &&
		   atoi_is("2147483647", DEC, INT_MAX) &&
		   atoi_is("-2147483648", DEC, INT_MIN);
}

static bool atoi_hex(void)
{
	return atoi_is("ff", HEX, 255) && atoi_is("-ff", HEX, -255) &&
		   atoi_is("2a", HEX, 42) && atoi_is("7fffffff", HEX, INT_MAX) &&
		   atoi_is("-80000000", HEX, INT_MIN) &&
		   atoi_is("FF", HEX, 0) // case matters: 'F' is not in the base
		   && atoi_is("FF", "0123456789ABCDEF", 255);
}

static bool atoi_binary(void)
{
	return atoi_is("101010", "01", 42) && atoi_is("-1", "01", -1) &&
		   atoi_is("1111111111111111111111111111111", "01", INT_MAX) &&
		   atoi_is("-10000000000000000000000000000000", "01", INT_MIN);
}

// The value of a character is its position in base, not anything about the
// character itself.
static bool atoi_custom_base(void)
{
	return atoi_is("vn", "poneyvif", 42) && atoi_is("-ny", "poneyvif", -20) &&
		   atoi_is("0", "9876543210", 9) && atoi_is("90", "9876543210", 9) &&
		   atoi_is("ba", "ab", 2) && atoi_is("yes", "sey", 21);
}

// Leading zeros, including a very long run of them.
static bool atoi_leading_zeros(void)
{
	static char buf[(1 << 16) + 8];

	memset(buf, '0', 1 << 16);
	strcpy(buf + (1 << 16), "42");
	return atoi_is("0000042", DEC, 42) && atoi_is("-00", DEC, 0) &&
		   atoi_is(buf, DEC, 42);
}

// Leading whitespace (all six, in any order) is skipped; nothing else is.
static bool atoi_whitespace(void)
{
	return atoi_is(" 42", DEC, 42) && atoi_is("\t42", DEC, 42) &&
		   atoi_is("\n42", DEC, 42) && atoi_is("\v42", DEC, 42) &&
		   atoi_is("\f42", DEC, 42) && atoi_is("\r42", DEC, 42) &&
		   atoi_is("\r\f\v\n\t   -42", DEC, -42) &&
		   // Not whitespace: other control bytes, DEL, NBSP, NEL.
		   atoi_is("\x01" "42", DEC, 0) && atoi_is("\x1c" "42", DEC, 0) &&
		   atoi_is("\x7f" "42", DEC, 0) && atoi_is("\xa0" "42", DEC, 0) &&
		   atoi_is("\x85" "42", DEC, 0) && atoi_is("\x8b" "42", DEC, 0);
}

// Signs come after the whitespace, right before the digits.
static bool atoi_sign_position(void)
{
	return atoi_is("- 42", DEC, 0) && atoi_is("+ 42", DEC, 0) &&
		   atoi_is("42-", DEC, 42) && atoi_is("4-2", DEC, 4) &&
		   atoi_is("-", DEC, 0) && atoi_is("+", DEC, 0) &&
		   atoi_is("  -", DEC, 0) && atoi_is("-0", DEC, 0);
}

// Piscine ft_atoi: any number of signs, an odd number of '-' is negative.
static bool atoi_multiple_signs(void)
{
	return atoi_is("--42", DEC, 42) && atoi_is("---42", DEC, -42) &&
		   atoi_is("-+-+-42", DEC, -42) && atoi_is("+-+-42", DEC, 42) &&
		   atoi_is("++++42", DEC, 42) && atoi_is(" \t-+--+ff", HEX, -255) &&
		   atoi_is("-+-", DEC, 0);
}

// Reading stops at the first character that is not in base.
static bool atoi_stops(void)
{
	return atoi_is("42abc", DEC, 42) && atoi_is("4 2", DEC, 4) &&
		   atoi_is("1+2", DEC, 1) && atoi_is("12\x80" "3", DEC, 12) &&
		   atoi_is("10201", "01", 2) && atoi_is("ffg1", HEX, 255) &&
		   atoi_is("x42", DEC, 0);
}

static bool atoi_empty_str(void)
{
	return atoi_is("", DEC, 0) && atoi_is("   ", DEC, 0) &&
		   atoi_is(WHITESPACE, HEX, 0);
}

// Too short.
static bool atoi_base_too_short(void)
{
	return atoi_is("0", "", 0) && atoi_is("", "", 0) &&
		   atoi_is("1", "1", 0) && atoi_is("111", "1", 0) &&
		   atoi_is("-aaa", "a", 0) && atoi_is("1", "01", 1); // 2 is enough
}

// NULL str or base: 0, no crash.
static bool atoi_null_args(void)
{
	char str[] = "42";
	char base[] = DEC;
	const int a = ft_atoi_base(NULL, base);
	const int b = ft_atoi_base(str, NULL);
	const int c = ft_atoi_base(NULL, NULL);

	if (a || b || c)
		fprintf(stderr,
				"  (NULL, base)=%d (str, NULL)=%d (NULL, NULL)=%d, want 0\n",
				a, b, c);
	return !a && !b && !c;
}

// A '+', a '-' or a whitespace anywhere in base: inserted at every position
// of "0123456789".
static bool atoi_base_forbidden_chars(void)
{
	static const char forbidden[] = "+-" WHITESPACE;
	char base[16];

	for (size_t f = 0; f < sizeof(forbidden) - 1; f++)
		for (size_t pos = 0; pos <= 10; pos++)
		{
			memcpy(base, DEC, pos);
			base[pos] = forbidden[f];
			strcpy(base + pos + 1, &DEC[pos]);
			if (!rejected(base))
				return false;
		}
	return rejected("+-") && rejected("  ") && rejected("\t\n");
}

// Every pair of positions holding the same character in a 10-character base,
// and duplicates that are only equal as bytes.
static bool atoi_base_duplicates(void)
{
	char base[16];

	for (size_t i = 0; i < 10; i++)
		for (size_t j = i + 1; j < 10; j++)
		{
			strcpy(base, DEC);
			base[j] = base[i];
			if (!rejected(base))
				return false;
		}
	return rejected("00") && rejected("abca") && rejected("poneyvifp") &&
		   rejected("\xff\x01\xff") && rejected("\x80\x81\x80");
}

// Characters that differ only by their high bit are different characters
// (a check that masks to 7 bits sees duplicates), and other control bytes
// are not whitespace.
static bool atoi_base_not_duplicates(void)
{
	return atoi_is("\xe1" "a", "a\xe1", 2) &&
		   atoi_is("\x81\x01", "\x01\x81", 2) &&
		   atoi_is("\x02\x01", "\x01\x02", 2) &&
		   atoi_is("\x7f\x1c", "\x1c\x7f", 2);
}

static bool atoi_round_trip_classic(void)
{
	return round_trips("01") && round_trips("012") && round_trips("01234567") &&
		   round_trips(DEC) && round_trips(HEX) &&
		   round_trips("0123456789ABCDEF") && round_trips("poneyvif") &&
		   round_trips("9876543210");
}

// Every base length from 2 to 36.
static bool atoi_round_trip_lengths(void)
{
	static const char all[] = "0123456789abcdefghijklmnopqrstuvwxyz";
	char base[64];

	for (size_t len = 2; len < sizeof(all); len++)
	{
		memcpy(base, all, len);
		base[len] = 0;
		if (!round_trips(base))
		{
			fprintf(stderr, "  base of length %zu\n", len);
			return false;
		}
	}
	return true;
}

// Bytes above 0x7f as digits: a lookup indexed by a signed char reads before
// its table.
static bool atoi_high_bytes(void)
{
	char base[130];

	for (int i = 0; i < 128; i++)
		base[i] = (char)(0x80 + i);
	base[128] = 0;
	if (!round_trips(base) || !round_trips("\xff\xfe") ||
		!round_trips("0\x80" "1\xff"))
		return false;
	// Reversed: the digit worth 0 is 0xff.
	for (int i = 0; i < 128; i++)
		base[i] = (char)(0xff - i);
	return round_trips(base);
}

// The biggest valid base: every byte from 0x01 to 0xff except the signs and
// whitespace (247 digits).
static bool atoi_biggest_base(void)
{
	char base[256];
	size_t len = 0;

	for (int c = 1; c < 256; c++)
		if (c != '+' && c != '-' && !strchr(WHITESPACE, c))
			base[len++] = (char)c;
	base[len] = 0;
	if (len != 247)
		return false;
	return round_trips(base) && atoi_is("\x02\x01", base, 247) &&
		   atoi_is("\xff", base, 246);
}

// str ends on the last byte of a page, base too: any read past their nul
// faults. Also str and base starting on the first byte of a page.
static bool atoi_page_guard(void)
{
	size_t page;
	char *ps = guarded_page(&page);
	char *pb = guarded_page(&page);
	bool ok = ps && pb;
	static const char *cases[][3] = {
		{"42", DEC, "42"},		  {"-ff", HEX, "-255"}, {"", DEC, "0"},
		{"   ", DEC, "0"},		  {"7", "01", "0"},		{"-", DEC, "0"},
		{"101", "01", "5"},		  {"1", "1", "0"},		{"1", "", "0"},
		{"1", "0123+", "0"},	  {"1", "0121", "0"},	{"z", "xyz", "2"},
		{"\t+-+12", DEC, "-12"},
	};

	for (size_t i = 0; ok && i < sizeof(cases) / sizeof(*cases); i++)
	{
		const size_t ls = strlen(cases[i][0]) + 1;
		const size_t lb = strlen(cases[i][1]) + 1;
		const int want = atoi(cases[i][2]);
		char *s_end = memcpy(ps + page - ls, cases[i][0], ls);
		char *b_end = memcpy(pb + page - lb, cases[i][1], lb);

		ok = ft_atoi_base(s_end, b_end) == want;
		if (ok)
		{
			char *s_start = memcpy(ps, cases[i][0], ls);
			char *b_start = memcpy(pb, cases[i][1], lb);
			ok = ft_atoi_base(s_start, b_start) == want;
		}
		if (!ok)
			fprintf(stderr, "  case #%zu (\"%s\")\n", i, cases[i][0]);
	}
	if (ps)
		release_page(ps, page);
	if (pb)
		release_page(pb, page);
	return ok;
}

// rbx, rbp and r12-r15 hold the same values after the call (System V ABI).
static bool atoi_callee_saved(void)
{
	char str[] = " \t-+-2a";
	char base[] = HEX;
	const int got = (int)unit_checked_call(
		(void (*)(void))ft_atoi_base, (uint64_t)(uintptr_t)str,
		(uint64_t)(uintptr_t)base, 0, 0);

	if (got != 42)
		fprintf(stderr, "  got %d, want 42\n", got);
	return callee_saved_ok() && got == 42;
}

int main(void)
{
	ASSERT("ft_atoi_base classic", isolated(atoi_classic));
	ASSERT("ft_atoi_base hexadecimal", isolated(atoi_hex));
	ASSERT("ft_atoi_base binary", isolated(atoi_binary));
	ASSERT("ft_atoi_base value is the position in base",
		   isolated(atoi_custom_base));
	ASSERT("ft_atoi_base leading zeros", isolated(atoi_leading_zeros));
	ASSERT("ft_atoi_base leading whitespace", isolated(atoi_whitespace));
	ASSERT("ft_atoi_base sign position", isolated(atoi_sign_position));
	ASSERT("ft_atoi_base multiple signs (piscine ft_atoi)",
		   isolated(atoi_multiple_signs));
	ASSERT("ft_atoi_base stops at first char not in base",
		   isolated(atoi_stops));
	ASSERT("ft_atoi_base empty or blank str", isolated(atoi_empty_str));
	ASSERT("ft_atoi_base invalid: base too short",
		   isolated(atoi_base_too_short));
	ASSERT("ft_atoi_base invalid: NULL str or base", isolated(atoi_null_args));
	ASSERT("ft_atoi_base invalid: sign or whitespace in base",
		   isolated(atoi_base_forbidden_chars));
	ASSERT("ft_atoi_base invalid: duplicates in base",
		   isolated(atoi_base_duplicates));
	ASSERT("ft_atoi_base valid: no false duplicate",
		   isolated(atoi_base_not_duplicates));
	ASSERT("ft_atoi_base round trips, usual bases",
		   isolated(atoi_round_trip_classic));
	ASSERT("ft_atoi_base round trips, base length 2..36",
		   isolated(atoi_round_trip_lengths));
	ASSERT("ft_atoi_base bytes above 0x7f in base", isolated(atoi_high_bytes));
	ASSERT("ft_atoi_base biggest base (247 digits)",
		   isolated(atoi_biggest_base));
	ASSERT("ft_atoi_base no read past the nul", isolated(atoi_page_guard));
	ASSERT("ft_atoi_base callee-saved registers", isolated(atoi_callee_saved));
}
