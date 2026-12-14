global	ft_list_push_front
extern	malloc
section	.note.GNU-stack noalloc noexec nowrite progbits

struc	s_list
	.data:	resq	1
	.next:	resq	1
endstruc

section	.text
ft_list_push_front:
	ret
