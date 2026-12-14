global	ft_atoi_base
section	.note.GNU-stack noalloc noexec nowrite progbits

section	.bss
base_check_buff:	resb	256

section	.text
ft_atoi_base:

.check_base_start:
	xor	rax, rax
._loop:
	cmp	byte [rsi + rax], 0
	je	._check_base_end
	; check duplicate
	jmp	._check_duplicate
.__loop_continue
	inc	rax
	jmp	._loop
._check_duplicate:
	; je regarde byte [base_check_buff + byte [rsi + rax]]
	jmp	.__loop_continue
._check_base_end:
	; check la taille

.btoi:

.done:
	ret
