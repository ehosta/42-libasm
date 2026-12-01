global	ft_calloc

section	.text
ft_calloc:
	push	rbp
	mov	rbp, rsp

	mul	rdi, rsi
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
	jump	.done

.done:
	leave
	ret
