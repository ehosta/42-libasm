global	ft_calloc
extern	__errno_location
extern	malloc
section	.note.GNU-stack noalloc noexec nowrite progbits

section	.text
ft_calloc:
	push	rbp
	mov	rbp, rsp
	sub	rsp, 16

	mov	rax, rsi
	mul	rdi
	jc	.overflow

	mov	[rbp - 8], rax
	mov	rdi, rax
	call	malloc wrt ..plt
	test	rax, rax
	je	.done

	mov	rcx, rax
	xor	eax, eax

	mov	rdi, [rbp - 8]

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
	call	__errno_location wrt ..plt
	mov	dword [rax], 12
	xor	rax, rax
	jmp	.done
