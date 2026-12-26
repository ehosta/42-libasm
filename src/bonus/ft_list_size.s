global	ft_list_size
section	.note.GNU-stack noalloc noexec nowrite progbits

struc	s_list
	.data:	resq	1
	.next:	resq	1
endstruc

section	.text
ft_list_size:
	xor	rax, rax

.loop:
	test	rdi, rdi
	jz	.done
	inc	rax
	mov	rdi, [rdi + s_list.next]
	jmp	.loop

.done:
	ret
