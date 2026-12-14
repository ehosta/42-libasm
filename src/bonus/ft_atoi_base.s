global	ft_atoi_base
section	.note.GNU-stack noalloc noexec nowrite progbits

section	.rodata
	forbidden_chars	db	"+-", 10, 13, 11, 9, " ", 0

section	.bss
	base_buff:	resb	256

section	.text
ft_atoi_base:

.check_base_start:
	xor	rax, rax

._loop:
	movzx	edx, byte [rsi + rax]
	cmp	rdx, 0
	je	._check_base_end
	jmp	._check_valid
._loop_continue:
	inc	rax
	jmp	._loop

._check_valid:
	xor	rcx, rcx
._check_valid_loop:
	lea	r8, [rel forbidden_chars]
	cmp	byte [r8 + rcx], 0
	je	._loop_continue
	cmp	[r8 + rcx], dl
	je	.err
	inc	rcx
	jmp	._check_valid_loop

._check_base_end:
	cmp	rax, 1
	jbe	.err


.btoi:
	xor	rax, rax
	ret

.done:
	xor	rax, rax
	ret

.err:
	xor	rax, rax
	ret
