global	ft_calloc
extern	malloc
section .note.GNU-stack noalloc noexec nowrite progbits

section	.text
ft_calloc:
	push	rbp
	mov	rbp, rsp

	mov	rax, rsi
	mul	rdi
	call	malloc wrt ..plt
	test	rax, rax
	je	.done

	mov	rcx, rax
	xor	rax, rax

.loop:
	mov	byte [rcx + rax], 0
	cmp	rax, rdi
	jl	.done
	add	rax, 1
	jmp	.loop

.done:
	leave
	ret
