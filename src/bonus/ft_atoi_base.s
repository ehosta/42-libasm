global	ft_atoi_base
section	.note.GNU-stack noalloc noexec nowrite progbits
default	rel

section	.rodata
	forbidden_chars	db	"+-", 10, 13, 11, 9, " ", 0
	white_spaces	db	"+", 10, 13, 11, 9, " ", 0
	digits		db	"0123456789", 0

section	.bss
	base_buff:	resb	256

section	.text
ft_atoi_base:
	; prologue
	push	rbp
	mov	rbp, rsp
	sub	rsp, 16

	; reset for counter
	xor	rax, rax

	; main loop to check each char of the base
.base_loop:
	movzx	edx, byte [rsi + rax]
	cmp	rdx, 0
	je	.base_end ; if its the end of the base
	jmp	.base_check ; otherwise check if the char is valid
.base_loop_continue:
	inc	rax
	jmp	.base_loop

.base_check:
	xor	rcx, rcx
.base_check_loop:
	; loop to check on each forbidden char
	lea	r8, [forbidden_chars]
	cmp	byte [r8 + rcx], 0
	je	.base_loop_continue
	cmp	[r8 + rcx], dl
	je	.err ; the base char is in the forbidden chars buffer

	lea	r9, [base_buff]
	cmp	byte [r9 + rcx], 0
	jne	.err
	mov	byte [r9 + rcx], 1

	inc	rcx
	jmp	.base_check_loop

	; when the base check is finished, check the length and then go to btoi
.base_end:
	cmp	rax, 1
	jbe	.err

.btoi:
	push	rax
	push	rbx
	xor	rax, rax
	lea	r8, [white_spaces]
	lea	r9, [digits]
	xor	r10, r10
	inc	r10b

	; main loop
.btoi_loop:
	xor	rcx, rcx
	cmp	byte [rdi + rcx], 0
	je	.done
	movzx	edx, byte [rdi + rcx]

	xor	rbx, rbx
.btoi_loop_ws_loop:
	cmp	dl, byte [r8 + rbx]
	je	.btoi_loop_ws_loop_continue
	jmp	.btoi_loop_ws_sign
.btoi_loop_ws_loop_continue:
	inc	rcx
	jmp	.btoi_loop_ws_loop

.btoi_loop_ws_sign:
	cmp	rdx, "-"
	je	.btoi_loop_ws_sign_minus
	jmp	.btoi_loop_digits
.btoi_loop_ws_sign_minus:
	neg	r10b
	jmp	.btoi_loop_ws_loop_continue

.btoi_loop_digits:
	inc	rax

.done:
	pop	rbx
	imul	rax, r10
	leave
	ret

.err:
	xor	rax, rax
	jmp	.done
