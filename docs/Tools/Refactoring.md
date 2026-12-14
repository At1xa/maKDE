Prove that a source rewrite keeps its meaning.

## Synopsis

**luajit scripts/irdiff.lua** [**-v**] [**-r** *rev*] *file* ...

**luajit scripts/codegen.lua** **save** | **diff** *dir*

**luajit scripts/demacro.lua** [**-n**] *file* [*name* ...]

**luajit scripts/decomma.lua** *file* ...

**luajit scripts/rename.lua** *old*=*new* ... **--** *file* ...

## Description

A readability change should leave the compiled program alone. These tools
make the rewrite mechanical and check the result twice: against the source's
meaning and against the shipped machine code.

**irdiff.lua** compiles *rev* (default `HEAD`) and the work tree of each file
at `-O0` without debug information, using the flags of the file's **make**
rule. The tool lists the functions whose LLVM IR differs, and **-v** prints each
difference.

Inlining and scheduling cannot hide or invent a difference at that level.
A listed function changed meaning, or returns a structure by another route.
For example, `f(); return s;` elides the copy that `return f(), s;` makes.

**codegen.lua save** records, for every Mach-O image in `build/`, the hash of
its `__TEXT,__text` section and of each function with addresses and
immediates removed. **diff** reports the images whose code changed and names
the functions. "layout only" means every function matches and only addresses
moved. Build every image first, for example by naming the targets listed in
the saved directory.

**demacro.lua** expands a file's own alias macros: an identifier, a single
call or a token paste. Macros with their own logic, control flow or
stringizing stay, and **-n** lists both groups. Naming macros expands exactly
those.

**decomma.lua** splits comma-operator chains in statement position into one
statement per line. A chain that formed the body of an unbraced `if`, `else`
or loop gains braces; loop macros such as `REP(i, n)` count as loops.

**rename.lua** renames identifiers outside strings and comments.

After any of these, format the changed files with the suckless C formatter,
then check each changed file with **irdiff.lua**.

## Files

- `scripts/ctokens.lua`: The C tokenizer shared by the rewriting tools.

## Examples

Check a refactor of the panel host against the previous commit:

```
luajit scripts/irdiff.lua -r HEAD~1 src/panel/panel-host.c
```

Prove a tree-wide rewrite against machine code:

```
luajit scripts/codegen.lua save /tmp/base
# rewrite, then rebuild the same images
luajit scripts/codegen.lua diff /tmp/base
```

## See Also

[Tests](Tests.md)
