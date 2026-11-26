# AST-to-IL TODOs

Direct GoogleTest run: 47 passed, 8 failed. None of the eight failing cases reaches interpreter execution. The field-access case writes an assembly, but reloading it fails. The unoptimized ternary passes.

## Field access round-trip

Lowering emits alloca, offs, sta, and lda. Assembly reload fails with
an out-of-range type index. CloneVar registers a destination type
but retains the source type ID. Cloned type and field operands also
retain their source metadata IDs.
Test: LoweringNodes/ILLoweringDeathTest.CompilesAndReloads/MemberAccess

## Swizzle

The builder overwrites the preceding ldarg with the swizzle. The
swizzle then reads an undefined parameter, and RPOMerger rejects
the IL before assembly emission.
Test: LoweringNodes/ILLoweringDeathTest.CompilesAndReloads/Swizzle

## Optimized ternary

Both arms define the same temp in the initial IL. SSA versions the
two writes but does not insert phis for temps. The return reads an
undefined version, dead-code elimination removes both arm results,
and RPOMerger rejects the remaining IL.
Test: InterpreterLoweringDeathTest.ExecutesOptimizedTernary

## Void calls and returns

The builder creates a return with a null operand. The IL printer
dereferences that operand before the assembly is written.
Tests: OptimizationModes/InterpreterDeathTest.ExecutesVoidCall/0 and /1

## Array indexer

ModuleBuilder does not convert array types. It asserts before the
indexer can be lowered.
Test: LoweringNodes/ILLoweringDeathTest.CompilesAndReloads/Indexer

## Initializer list

Semantic checking has no registered initializer-list handler.
Compilation asserts before IL lowering.
Test: LoweringNodes/ILLoweringDeathTest.CompilesAndReloads/InitializerList

## Constructor

Semantic resolution rejects this.field in the constructor body
before IL lowering.
Test: LoweringNodes/ILLoweringDeathTest.CompilesAndReloads/Constructor
