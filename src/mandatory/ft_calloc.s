global	ft_calloc
extern	malloc
section	.note.GNU-stack noalloc noexec nowrite progbits

section	.text
ft_calloc:
	push	rbp
	mov	rbp, rsp

	mov	rax, rsi
	mul	rdi
	mov	rdi, rax
	call	malloc wrt ..plt
	test	rax, rax
	je	.done

	mov	rcx, rax
	xor	rax, rax

.loop:
	cmp	rax, rdi
	je	.done_bzero
	mov	byte [rcx + rax], 0
	add	rax, 1
	jmp	.loop

.done_bzero:
	mov	rax, rcx

.done:
	leave
	ret
