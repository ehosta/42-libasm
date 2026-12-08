global	ft_calloc
extern	__errno_location
extern	malloc
section	.note.GNU-stack noalloc noexec nowrite progbits

section	.text
ft_calloc:
	push	rbp
	mov	rbp, rsp
	sub	rsp, 8

	mov	rax, rsi
	mul	rdi
	jc	.overflow

	mov	rdi, rax
	push	rdi
	call	malloc wrt ..plt
	test	rax, rax
	je	.done

	mov	rcx, rax
	xor	rax, rax

	pop	rdi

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

.overflow:
	mov	rax, 12
	push	rax
	call	__errno_location wrt ..plt
	pop	rdx
	mov	[rax], rdx
	xor	rax, rax
	jmp	.done
