%include "abi.inc"

; int eng_streq(const char *a, const char *b)
proc eng_streq
  xor ecx, ecx
.next:
  movzx eax, byte [rdi + rcx]
  cmp al, [rsi + rcx]
  jne .differ
  inc rcx
  test al, al
  jnz .next
  mov eax, 1
  return
.differ:
  xor eax, eax
  return
endproc

; u64 eng_parse_u64(const char *s). Stops at the first non-digit.
proc eng_parse_u64
  xor eax, eax
.next:
  movzx ecx, byte [rdi]
  sub ecx, '0'
  cmp ecx, 9
  ja .done
  lea rax, [rax + rax * 4]
  lea rax, [rcx + rax * 2]
  inc rdi
  jmp .next
.done:
  return
endproc
