global	ft_simd_memchr
section	.note.GNU-stack noalloc noexec nowrite progbits

struc	s_list
	.data:	resq	1
	.next:	resq	1
endstruc

section	.text
ft_simd_memchr:
	ret
