# HXSL Intermediate Language (IL)

HXSL IL is the compiler backend's instruction representation. This reference uses the text printed by the backend to describe how instructions operate on values and transfer control. The interpreter runs the encoded instructions it supports.

## Values and variable IDs

An operand may be a variable, an immediate constant, or an instruction-specific reference such as a label, function, type, or field. A result is printed on the left of `=`. In `%tmp0_1: float = mul %var0_0: float, 2`, the instruction multiplies the value in `%var0_0` by the immediate `2` and writes the result to `%tmp0_1`.

A variable ID contains a 32-bit index, 31 version bits, and a one-bit `tmp` flag. The listing prints the version before the index, so `%tmp0_1: float` has version zero, index one, and type `float`.

- `%var` identifies a variable from the source program.
- `%tmp` identifies a compiler-generated intermediate.
- The version bits are independent of the `tmp` flag and can distinguish definitions of either kind of variable during optimization.

## Control flow

`jmp #label` transfers control to the named block. `jz #label, condition` jumps when the condition is zero, and `jnz #label, condition` jumps when it is nonzero. If the condition does not trigger the jump, execution falls through to the next instruction. The condition appears as an operand, so an optimizer can trace its definition without inferring it from instruction order.

The following listing returns three times the argument when it is greater than three and twice the argument otherwise.

```text
{
    %var0_0: float = ldarg 0
    %tmp0_0: bool = gt %var0_0: float, 3
    jnz #loc_0, %tmp0_0: bool
    %tmp0_1: float = mul %var0_0: float, 2
    jmp #loc_1
loc_0:
    %tmp0_1: float = mul %var0_0: float, 3
loc_1:
    ret %tmp0_1: float
}
```

When optimization proves a branch condition is constant, it can remove the untaken edge and any blocks that become unreachable. For example, a function that returns `11` when `2 > 1` and `22` otherwise optimizes to a single `ret 11`.

## Calls and memory

`ldarg` reads an incoming argument by its zero-based index. A `call` carries the target function and the ordered list of argument operands. A call can have a result, and a call with no result can still have side effects. `ret` ends the current function and carries a value when the function returns one.

`alloca` reserves stack storage, `addr` obtains a variable's address, and `offs` computes a field address from a base address. `lda` reads through an address and `sta` writes through one. `mov` copies a value to a variable.

`ldrefarg` and `strefarg` are reserved for planned `in` and `out` reference-parameter handling.

## SSA during optimization

The optimizer can use the version bits to put variables into static single assignment (SSA) form. At a control-flow join, a phi pseudo-instruction selects the incoming value associated with the predecessor edge taken. Executable IL can assign the same variable on different paths, as shown by the two writes to `%tmp0_1` above.

See [the opcode definitions](backend/include/il/instruction.hpp) for the individual instruction descriptions and [the optimization fixtures](tests/il_optimization_tests) for more examples of emitted IL.
