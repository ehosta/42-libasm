global	ft_write
extern	__errno_location
section	.note.GNU-stack noalloc noexec nowrite progbits

section	.text
ft_write:
	xor	rax, rax
	inc	rax
	syscall
	cmp	rax, 0
	jl	.error
	ret

.error:
	push	rbp
	mov	rbp, rsp
	sub	rsp, 8

	neg	rax
	push	rax
	call	__errno_location wrt ..plt
	pop	rdx
	mov	[rax], edx
	mov	rax, -1

	leave
	ret
