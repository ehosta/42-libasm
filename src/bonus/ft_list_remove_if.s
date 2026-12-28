global	ft_list_remove_if
extern	free
section	.note.GNU-stack noalloc noexec nowrite progbits

struc	s_list
	.data:	resq	1
	.next:	resq	1
endstruc

section	.text
ft_list_remove_if:
	push	rbp
	mov	rbp, rsp
	sub	rsp, 64

	mov	[rbp - 8], rdi
	mov	[rbp - 16], rsi
	mov	[rbp - 24], rdx
	mov	[rbp - 32], rcx

	test	rdi, rdi
	jz	.done
	mov	rax, [rdi]
	mov	[rbp - 40], rax

	mov	qword [rbp - 48], 0

.loop:
	mov	rax, [rbp - 40]
	test	rax, rax
	jz	.done
	mov	rcx, [rax + s_list.next]
	mov	[rbp - 56], rcx

	mov	rdi, [rax + s_list.data]
	mov	rsi, [rbp - 16]
	call	[rbp - 24]
	test	eax, eax
	jz	.remove

	mov	rax, [rbp - 40]
	mov	[rbp - 48], rax
	jmp	.advance

.remove:
	mov	rcx, [rbp - 56]
	mov	rdx, [rbp - 48]
	test	rdx, rdx
	jz	.remove_head
	mov	[rdx + s_list.next], rcx
	jmp	.free_node

.remove_head:
	mov	rdx, [rbp - 8]
	mov	[rdx], rcx

.free_node:
	mov	rax, [rbp - 40]
	mov	rdi, [rax + s_list.data]
	call	[rbp - 32]
	mov	rdi, [rbp - 40]
	call	free wrt ..plt

.advance:
	mov	rax, [rbp - 56]
	mov	[rbp - 40], rax
	jmp	.loop

.done:
	leave
	ret
