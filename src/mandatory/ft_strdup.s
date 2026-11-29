global	ft_strdup
extern	malloc
extern	ft_strlen
extern	ft_strcpy

section	.text
ft_strdup:
	push	rbx
	mov	rbx, rdi

	call	ft_strlen
	mov	rdi, rax

	inc	rdi
	call	malloc wrt ..plt
	test	rax, rax
	je	.done

	mov	rdi, rax
	mov	rsi, rbx
	call	ft_strcpy

.done:
	pop	rbx
	ret
