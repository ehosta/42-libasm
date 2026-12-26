global	ft_list_push_front
extern	malloc
section	.note.GNU-stack noalloc noexec nowrite progbits

struc	s_list
	.data:	resq	1
	.next:	resq	1
endstruc

section	.text
ft_list_push_front:
	push	rbp
	mov	rbp, rsp
	sub	rsp, 16

	test	rdi, rdi
	jz	.done

	push	rdi
	push	rsi

	mov	rdi, 16
	call	malloc wrt ..plt
	test	rax, rax
	jz	.done

	pop	rsi
	pop	rdi

	mov	rcx, [rdi]
	mov	[rax], rsi
	mov	[rax + s_list.next], rcx
	mov	[rdi], rax

.done:
	xor	rax, rax
	leave
	ret
