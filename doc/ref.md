# gk Reference Manual

New to gk? Try the [tutorial](tutorial.md) first. If you already know **k3**, see [gk vs k3](k3.md) for dialect differences.

## Contents

- [Types](#types)
  - [Special Values](#special-values)
  - [Atoms, Vectors, and Lists](#atoms-vectors-and-lists)
  - [Big Vectors](#big-vectors)
- [Verbs](#verbs)
  - [Dyadic Conformability](#dyadic-conformability)
  - [Numeric Type Rules](#numeric-type-rules)
  - [Dyadic](#dyadic)
    - [`a+x` plus](#d-plus)
    - [`a-x` minus](#d-minus)
    - [`a*x` times](#d-times)
    - [`a%x` divide](#d-divide)
    - [`a&x` min / and](#d-min-and)
    - [`a|x` max / or](#d-max-or)
    - [`a<x` less](#d-less)
    - [`a>x` greater](#d-greater)
    - [`a=x` equal](#d-equal)
    - [`a~x` match](#d-match)
    - [`a . x` apply](#d-apply)
    - [`a!x` mod / dict](#d-mod-dict)
    - [`a@x` at / index](#d-at-index)
    - [`a?x` find](#d-find)
    - [`a#x` take / reshape](#d-take-reshape)
    - [`a_x` drop / cut](#d-drop-cut)
    - [`a^x` power](#d-power)
    - [`a,x` join](#d-join)
    - [`a$x` cast / pad](#d-cast-pad)
  - [Monadic](#monadic)
    - [`+x` flip](#m-flip)
    - [`-x` negate](#m-negate)
    - [`*x` first](#m-first)
    - [`%x` reciprocal](#m-reciprocal)
    - [`&x` where](#m-where)
    - [`|x` reverse](#m-reverse)
    - [`<x` grade up](#m-grade-up)
    - [`>x` grade down](#m-grade-down)
    - [`=x` group](#m-group)
    - [`~x` not](#m-not)
    - [`. x` value](#m-value)
    - [`!x` enumerate / keys](#m-enumerate)
    - [`@x` atom](#m-atom)
    - [`?x` unique](#m-unique)
    - [`#x` count](#m-count)
    - [`_x` floor](#m-floor)
    - [`^x` shape](#m-shape)
    - [`,x` enlist](#m-enlist)
    - [`$x` string from data](#m-string)
  - [Triadic](#triadic)
    - [`@[x;i;f]` amend](#t-amend-at)
    - [`.[x;i;f]` amend at depth](#t-amend-dot)
    - [`_[n;f;x]` slide](#t-slide)
  - [Tetradic](#tetradic)
    - [`@[x;i;f;y]` amend](#q-amend-at)
    - [`.[x;i;f;y]` amend at depth](#q-amend-dot)
- [Adverbs](#adverbs)
  - [each `f'x`](#adv-each)
  - [each `x f'y`](#adv-each-dyad)
  - [each `f'[x;y;z]`](#adv-each-multi)
  - [scanm `f\x`](#adv-scanm)
  - [do `n f\x`](#adv-do-scan)
  - [while `b f\x`](#adv-while-scan)
  - [eachleft `x f\y`](#adv-eachleft)
  - [scand `f\x`](#adv-scand)
  - [scan `f\[x;y;…]`](#adv-scan)
  - [overm `f/x`](#adv-overm)
  - [do `n f/x`](#adv-do-over)
  - [while `b f/x`](#adv-while-over)
  - [eachright `x f/y`](#adv-eachright)
  - [overd `f/x`](#adv-overd)
  - [over `f/[x;y;…]`](#adv-over)
  - [eachprior `ep[f;x]`](#adv-eachprior)
  - [notes](#adv-notes)
- [Indexing](#indexing)
  - [Index at Depth](#index-at-depth)
  - [Dictionary Indexing](#dictionary-indexing)
- [Assignment](#assignment)
  - [Quiet Values](#quiet-values)
  - [Global Assignment](#global-assignment)
- [Dictionaries](#dictionaries)
  - [Creation](#creation)
  - [Access](#access)
  - [Update](#update)
  - [Dimensional Indexing](#dimensional-indexing)
  - [Elided Index Dimension](#elided-index-dimension)
- [Functions (Lambdas)](#functions-lambdas)
  - [Closures](#closures)
- [Valence](#valence)
  - [What is Valence?](#valence-what)
  - [Valence Zero?](#valence-zero)
  - [Prototypes](#valence-prototypes)
  - [Applying Functions to Empty Vectors](#valence-empty)
  - [Why `[]` Passes `nul`](#valence-empty-brackets)
  - [Minimum Valence is 1](#valence-minimum)
  - [Dictionaries](#valence-dictionaries)
  - [Summary](#valence-summary)
- [Compositions](#compositions)
  - [Juxtaposition Rule](#compositions-rule)
  - [Application Spellings](#compositions-apply)
  - [Divergence from K3](#compositions-k3)
- [Builtins](#builtins)
  - [Math](#math)
  - [Bitwise and Integer](#bitwise-and-integer)
  - [Number Theory](#number-theory)
  - [String](#string)
  - [List](#list)
  - [Conversion and Serialization](#conversion-and-serialization)
  - [Time](#time)
  - [Random](#random)
  - [I/O](#io)
  - [System](#system)
  - [Matrix](#matrix)
- [System Commands](#system-commands)
  - [Command Line](#command-line)
- [IPC](#ipc)
  - [Quick Start](#quick-start)
  - [Client](#client)
  - [Server](#server)
  - [Handlers](#handlers)
  - [Draining a Batch of Asyncs](#draining-a-batch-of-asyncs)
- [Timer](#timer)
  - [Quick Start](#timer-quick-start)
  - [Surface](#timer-surface)
  - [Set-form Validation](#timer-set-form-validation)
  - [Pass by Reference (sym)](#timer-pass-by-reference)
  - [Tick Output](#timer-tick-output)
  - [Semantics](#timer-semantics)
  - [Why a Builtin and Not `\t`?](#timer-why-builtin)
- [Watches](#watches)
  - [Quick Start](#watch-quick-start)
  - [Surface](#watch-surface)
  - [Which Assignments Fire](#watch-which-assignments)
  - [Re-entrancy](#watch-reentrancy)
  - [Errors](#watch-errors)
  - [Semantics](#watch-semantics)
- [Errors](#errors)
  - [Error Trapping](#error-trapping)

## Types

| Type | Code | Example | Description |
|------|------|---------|-------------|
| i32 | 1 | `42` | 32-bit signed integer |
| f64 | 2 | `3.14` | 64-bit IEEE float |
| char | 3 | `"a"` | single character |
| symbol | 4 | `` `name `` | interned string |
| dict | 5 | `.()` | dictionary |
| null | 6 | `nul` | null value |
| verb | 7 | `+`, `{x+y}` | primitive/lambda |
| i64 | 8 | `42j` | 64-bit signed integer |
| f32 | 9 | `3.14e` | 32-bit IEEE float |
| list | 0 | `(1;2.0;"a")` | heterogeneous list |
| i32 vector | -1 | `1 2 3` | homogeneous i32 array |
| f64 vector | -2 | `1 2 3.0` | homogeneous f64 array |
| char vector | -3 | `"abc"` | string |
| symbol vector | -4 | `` `a`b`c `` | symbol list |
| i64 vector | -8 | `1 2 3j` | homogeneous i64 array |
| f32 vector | -9 | `1 2 3.0e` | homogeneous f32 array |

### Special Values

| Type | Null | Infinity | -Infinity |
|------|------|----------|-----------|
| i32  | `0N` | `0I`     | `-0I`     |
| i64  | `0Nj`| `0Ij`    | `-0Ij`    |
| f32  | `0ne`| `0ie`    | `-0ie`    |
| f64  | `0n` | `0i`     | `-0i`     |
| null | `nul`|          |           |

**Negative zero.** IEEE floats carry a signed zero, and gk prints it: `-0.0`. It compares *equal* to `0.0` under `=`, `<`, `>` and `~`, and sorts and groups with it — but the sign survives where it is meaningful, so `1%-0.0` is `-0i` while `1%0.0` is `0i`, and `?` distinct keeps whichever zero it saw first. It arises on its own (`0.0*-1.0`, `ceil -0.1`, `rint -0.1`, `trunc -0.1`).

Inside a numeric vector literal a suffix types its token. An unsuffixed `-0` has no type of its own and takes the vector's, so `-0 1.0` is `-0.0 1.0` and `-0 1j` is the i64 vector `0 1`. `-0.0` and `-0.0e` are typed float and always keep their sign. A `-0j` is an i64, and [cannot appear in a float vector literal](#numeric-vector-literals) at all.

<a id="numeric-vector-literals"></a>
**Numeric vector literals.** An unsuffixed token has no type of its own and takes the vector's, so the width is not settled until the end of the literal or the first suffix:

```
  1 2 3          / i32
1 2 3
  1 2 3j         / the j makes it i64; the bare ints adopt
1 2 3j
  2j 3 4         / the suffix may sit anywhere
2 3 4j
  1.0 2 3        / f64
1 2 3.0
  1.0 2 3.0e     / the e makes it f32; the bare decimals narrow
1 2 3.0e
  1.2e 3.0 4
1.2 3 4.0e
```

Mixing `j` with **any** float token — a decimal, an exponent, an `e`-suffixed value, or a float sentinel — is a `parse` error. Write a [list](#atoms-vectors-and-lists) instead:

```
  1j 2.0
parse error
  (1j;2.0)       / a mixed list keeps both types
(1j;2.0)
```

Int nulls and infinities (`0N`, `0I`, `-0I`) are unsuffixed and adopt like any int, so `0N 2j` is an i64 vector (`0Nj 2j`) and `0N 2.0e` is an f32 vector. The float sentinels are typed: `0n`/`0i` are f64, `0ne`/`0ie` are f32. Adoption goes by **spelling**, not bit pattern: a digit token keeps its text value in a wider vector — `2147483647 1 2 3.0` is `2147483647.0 1 2 3` even though a bare `2147483647` *atom* saturates to `0I` — while a sentinel spelling keeps its meaning (`0I 1 2 3.0` is `0i 1 2 3`).

One lexing note: a **bare integer** takes the `e` suffix only through a decimal
point or exponent — `1.0e`, `1e0e` — because a trailing `e` after digits reads
as an unfinished exponent. `1e` is *not* an f32 literal: it lexes as `1`
followed by the name `e` (a `value` error when `e` is unbound). The `j` suffix
has no such collision (`1j` is fine).

### Atoms, Vectors, and Lists

An **atom** is a single value of any type.

```
  42
42
  3.14
3.14
```

A **vector** is a homogeneous array of atoms (type code < 0).

```
  1 2
1 2
  1.2 3.4
1.2 3.4
```

A **list** is a heterogeneous collection (type 0). Lists can contain atoms, vectors, or other lists.

```
  (1;2.0)
(1;2.0)
  (1;2 3;(`a;"asdf"))
(1
 2 3
 (`a;"asdf"))
```

A homogeneous list is automatically promoted to a vector.
```
  (1;2;3)
1 2 3
```

The `kv` builtin can be used to construct a non-promoted homogeneous list.
```
  kv 1 2 3
(1;2;3)
```

Most dyadic verbs operate element-wise on vectors and recurse into lists.

### Big Vectors

A vector's length is a 64-bit count, so vectors are not capped at the 32-bit
`2^31` limit familiar from older k implementations. The ceiling is `2^56`
elements; an operation that would exceed it fails with `wsfull` rather than
truncating or wrapping. (Actually running out of memory is a different matter:
it ends the process — see [Errors](#errors).)

Because a length can exceed the 32-bit integer range, the verbs that *produce* a
count or an index return an **i64** (`j`) instead of an i32 once the relevant
length reaches `2147483647` (`2^31-1`). Lengths up to `2147483646` still return
an i32, so small data is unaffected.

The threshold is `2^31-1` and not `2^31` because `2147483647` is the i32
infinity sentinel `0I` (see [Special Values](#special-values)): a count of
exactly that value could not be told apart from infinity, so it is the first
length that must be reported as an i64.

```
  a:2200000000j#"x"   / a 2.2-billion-element char vector
  #a                  / count: an i64 atom, because 2.2e9 > 2^31
2200000000j
  #5#a                / a small slice still counts as i32
5
  #a,a                / join is length-aware: 4.4 billion elements
4400000000j
```

This rule covers `#x` (count), `^x` (shape), `&x` (where), `<x`/`>x` (grade),
`=x` (group), `a?x` (find, including the bulk forms and the not-found result
`#a`), and `ss` (substring search positions) — each yields i64 results once its
source vector reaches `2147483647` elements.

The width is chosen from the **source** length, not the result length, so the
two are independent — a vector can be longer than `2^31` and still hold i32
elements:

```
  q:&2000000000 2000000000j / 4 billion indices into a 2-element source
  #q                        / the result is longer than 2^31 ...
4000000000j
  4:q                       / ... but its elements are i32: they only
-1                          /     have to address 2 positions
```

The reverse holds too: `&` of a 2.2-billion-element boolean vector yields i64
indices even when only a handful of bits are set, because the *source* is big.

Conversely, the verbs that *consume* a count or index accept an i64 (`j`)
argument, so a big vector can be built, reshaped, cut, indexed, and sampled at
i64 magnitudes:

```
  a@2199999999j       / index at an i64 position
"x"
  #2199999999j_a      / drop an i64 count
1
  3000000000j draw 10 / draw an i64 number of picks (see Random)
```

A note on literals: a bare integer literal larger than `2^31` saturates to `0I`
(int overflow), so a big count must be written with the `j` suffix
(`2200000000j`, not `2200000000`).

All verbs, builtins, adverbs, and the file-I/O forms (`1:`, `2:`, `5:`, `6:`,
and the `0:`/`1:` schema loaders) are big-vector aware and preserve i64 counts
end to end.

---

## Verbs

Common usage and examples. Expand "spec" for detailed type semantics.

<h3 id="dyadic-conformability">Dyadic Conformability</h3>

Dyadic verbs follow these rules:  
(using `+` as an example)

- atom + atom  
  Atoms always conform.
  ```
    1+2
  3
  ```
- atom + vector  
  Result is atom + each element of vector
  ```
    1 + 2 3 4
  3 4 5
  ```
- vector + atom  
  Result is each element of vector + atom
  ```
    2 3 4 + 1
  3 4 5
  ```
- vector + vector  
  Result is element-wise. Vectors must be the same length.
  ```
    1 2 3 + 4 5 6
  5 7 9
  ```
- atom + list  
  Result is atom + each element of list, recursively.
  ```
    1 + (2;3 4;(5;6 7))
  (3
   4 5
   (6
    7 8))
  ```
- list + atom  
  Result is each element of list, recursively, + atom.
  ```
    (2;3 4;(5;6 7)) + 1
  (3
   4 5
   (6
    7 8))
  ```
- vector + list  
  Result is each element of vector + each element of list.
  ```
    1 2 + (3 4;5 6)
  (4 5
   7 8)
  ```
- list + vector  
  Result is each element of list + vector.
  ```
    (3 4;5 6) + 1 2
  (4 5
   7 8)
  ```
- list + list  
  Result is each element of left list + each element of right list.
  ```
    (1 2;3 4) + (5 6;(7 8;9 10))
  (6 8
   (10 11
    13 14))
  ```

<h3 id="numeric-type-rules">Numeric Type Rules</h3>

Arithmetic verbs (`+` `-` `*` `%`):

- **Types:** numeric only — `i32`, `i64`, `f32`, `f64`
- **Promotion:** a dyad's result takes the wider of the two operand types. The
  one non-obvious case is `i64` with `f32` → `f64` (neither type contains the
  other, so the result widens to `f64`):

  | a \ x | `i32` | `i64` | `f32` | `f64` |
  |-------|-------|-------|-------|-------|
  | `i32` | `i32` | `i64` | `f32` | `f64` |
  | `i64` | `i64` | `i64` | `f64` | `f64` |
  | `f32` | `f32` | `f64` | `f32` | `f64` |
  | `f64` | `f64` | `f64` | `f64` | `f64` |

- **Sentinels:** a widening conversion maps a narrow type's null and
  infinities to the wide type's — `0N+1j` works in i64 space (`0N` arrives
  as `0Nj`), `0N+0.0e` is `0ne`, `0I+0.0` is `0i`. This also holds for the
  comparison verbs (`0N<-5000000000j` is `1`) and for unsuffixed sentinels
  in typed vector literals (`0N 0I 2j` is `0Nj 0Ij 2j`).

  Integer nulls and infinities (`0N`/`0I`) are `INT_MIN`-family bit patterns,
  **not** NaN, so they take part in wrapping integer arithmetic rather than
  propagating: `0I+1` is `0N` (i32 overflow wraps to null), and the widened
  `0I+1j` is likewise `0Nj` — identical to `0Ij+1j`. Only the **float** nulls
  are NaN and truly propagate (`0n+5.0` is `0n`, `0N+5.0e` is `0ne`). Adding
  zero across a widening preserves the sentinel unchanged (`0N+0j` is `0Nj`).
- **Errors:** `type error` if either operand is non-numeric

### Dyadic

<a id="d-plus"></a>
#### `a+x` (plus)

Arithmetic sum of `a` and `x`.

```
  2+3
5
  2+3.0
5.0
  1+1 2 3
2 3 4
  1 2 3+4 5 6
5 7 9
  1.5+1 2 3
2.5 3.5 4.5
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)  
[Numeric Type Rules](#numeric-type-rules)

**Errors:** `type` when an operand is non-numeric; `length` when the vectors differ in length.

</details>

<a id="d-minus"></a>
#### `a-x` (minus)

`a` minus `x`.

```
  5-3
2
  5-3.0
2.0
  10-1 2 3
9 8 7
  5 4 3-1 2 3
4 2 0
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)  
[Numeric Type Rules](#numeric-type-rules)

**Errors:** `type` when an operand is non-numeric; `length` when the vectors differ in length.

</details>

<a id="d-times"></a>
#### `a*x` (times)

Arithmetic product of `a` and `x`.

```
  3*4
12
  2*1 2 3
2 4 6
  2*-1 2 -3
-2 4 -6
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)  
[Numeric Type Rules](#numeric-type-rules)

**Errors:** `type` when an operand is non-numeric; `length` when the vectors differ in length.

</details>

<a id="d-divide"></a>
#### `a%x` (divide)

Arithmetic quotient of `a` and `x`.

```
  10%4
2.5
  12%1 2 3 4
12 6 4 3.0
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)  
[Numeric Type Rules](#numeric-type-rules)

**Errors:** `type` when an operand is non-numeric; `length` when the vectors differ in length. Division by zero yields infinity, not an error.

</details>

<a id="d-min-and"></a>
#### `a&x` (min / and)

Element-wise minimum for ints and floats (same shape rules as `+`). Also defined for char and sym (lexicographic min). On boolean-ish `0`/`1` ints, this is logical **and**.

```
  3&5
3
  0&1
0
  2&3.0
2.0
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)

**Types:** int, float, char, sym (pairwise); mixed int/float promotes to float where applicable.

**Errors:** `type` when an operand is non-numeric; `length` when the vectors differ in length.

</details>

<a id="d-max-or"></a>
#### `a|x` (max / or)

Element-wise maximum for ints and floats; max for char and sym. On boolean-ish `0`/`1` ints, logical **or**.

```
  3|5
5
  0|1
1
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)

**Types:** int, float, char, sym (pairwise); mixed int/float promotes to float where applicable.

**Errors:** `type` when an operand is non-numeric; `length` when the vectors differ in length.

</details>

<a id="d-less"></a>
#### `a<x` (less)

**Less than** — returns int `0` or `1`, element-wise with [Dyadic Conformability](#dyadic-conformability).

```
  3<5
1
  1 2 3<2 2 2
1 0 0
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)

**Types:** int, float, char, sym where the comparison is defined; mixed-type rules follow the implementation.

**Errors:** `type` for incomparable operands; `length` when the vectors differ in length.

</details>

<a id="d-greater"></a>
#### `a>x` (greater)

**Greater than** — returns int `0` or `1`, element-wise with [Dyadic Conformability](#dyadic-conformability).

```
  5>3
1
  1 2 3>2 2 2
0 0 1
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)

**Types:** int, float, char, sym where the comparison is defined; mixed-type rules follow the implementation.

**Errors:** `type` for incomparable operands; `length` when the vectors differ in length.

</details>

<a id="d-equal"></a>
#### `a=x` (equal)

**Equal** — returns int `0` or `1`, element-wise with [Dyadic Conformability](#dyadic-conformability).

```
  3=3
1
  1 2 3=2 2 2
0 1 0
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)

**Types:** int, float, char, sym where the comparison is defined; mixed-type rules follow the implementation.

**Errors:** `type` for incomparable operands; `length` when the vectors differ in length.

</details>

<a id="d-match"></a>
#### `a~x` (match)

Structural **match** (`1` if `a` and `x` have the same type and data, else `0`).

```
  1 2~1 2
1
  1 2~1 2.0
0
```

<details>
<summary>spec</summary>

Recurses into nested lists.

**Errors:** none — always returns `0` or `1`.

</details>

<a id="d-apply"></a>
#### `a . x` (apply)

Apply callable `a` to argument list `x` (typically `x` is a list of values).

```
  {x+y} . 1 2
3
```

Every callable takes `x` as its argument list, a projection included: `(1,) . ,2` is `(1,)[2]`, `(1,) . ()` is `(1,)[]`, and `(1,) . 2 3` is a `valence` error, two arguments for a function of one. It is `@` that hands its right side over whole: `(1,)@2 3` is `1 2 3`.

**A space is required between the dot and a name.** `.` is the one verb that needs it: a dot with a letter right after it joins a name, so written tight, `a.x` parses as **dot-indexing** (member access into a dictionary / namespace), not apply. Compare:

```
  a:{x*y}
  x:1 1
  a . x          / apply: a applied to x
1
  a.x            / dot-index: member `x of dict a -> unbound name
value error
a.x
^
```

This is the sole spacing exception among the dyads — everywhere else `a.x`-style juxtaposition is unambiguous.

Any other dot after a name is the verb and needs no space: `f.'t` is `f .'t`, `f.(1 2)` is `f . 1 2`, and `f.` alone is the projection `f .`. A digit after the dot makes a number, so `f.5` is `f` applied to `0.5`.

A projection is displayed with its two parts side by side (`1+`, `"abc"in`), except where they would read back as one token: a dot after a number, and a named verb or a file verb after a number or a symbol, are set off by a space — `1 2 3 .`, `1 2 3 in`, `` `f 0: `` (`1 2 3.` is a float vector, `` `fin `` a symbol). The members of a composition are spaced by the same rule: `abs floor`.

A value shown inside a function's display is written so that it reads back as that value. One whose spelling opens with a verb is closed in parentheses — `(,1)+`, `(!0),`, a dictionary — since `,1+` is the train of `,` and `1+`; `nul` is spelled out (`nul,`). In a composition a number or a symbol that would run into the literal after it is closed in parentheses, and a negative literal is set off by a space only where the minus would otherwise be the dyad, after a noun or a closing bracket: `(10 20 30)1 abs`, `(10 20 30) -1 abs`, but `2+-3 abs` and `abs-1+`. A number after a minus that would take it for its sign is set off the same way: `abs- 2+`. A noun in a train can stand in front of a verb only when the verb was held in a name (`b:+` then `w b abs`): it is applied to what the verb returns. Written side by side the verb would take it as a left operand, so the display writes the `@` that juxtaposition leaves out: `10 20 30@+abs`. A lambda with an adverb keeps its parentheses in front of another member: `({x+y}/)abs`.

A bare symbol reads the same way: `` `f.'t `` is `` `f .'t `` and `` `d. `` is the projection `` `d . ``. A symbol whose text is not a name or a dotted path is therefore written, and printed, with quotes: `` `"a." ``, `` `"a.1" ``, `` `"." ``. Such a symbol names nothing: used as a handle it reads as `nul`, like an undefined name.

**Empty right argument.** When `a` is *data*, `.` indexes at depth and an
empty path of **any** type is `a` itself.

```
  1 2 3 . !0
1 2 3
  10 . ()
10
```

The two things that hold items without being a vector are the exception, and only for the untyped `()`, which is the empty index there: `d . ()` is `d[]`, [the values of the dict](#valence-dictionaries), and `nul . ()` is `nul[]`, which is [`()`](#nul-index). A typed empty path is still the value itself (`d . !0` is `d`).

When `a` is a *function*, a typed empty as the argument list calls with
that type's **prototype** argument — `f . 0#0` is `f[0]`, `f . 0#0.0` is
`f[0.0]`, `f . !0j` is `f[0j]`, `f . ""` is `f[" "]`, `` f . 0#` `` is
`` f[`] `` — and `f . ()` is `f[]` (i.e. `f[nul]`).

<details>
<summary>spec</summary>

`a` must be callable with valence matching `n(x)` when `x` is a list of arguments.

**Errors:** `valence` when the argument count doesn't match `a`; otherwise whatever error `a` itself raises.

</details>

<a id="d-mod-dict"></a>
#### `a!x` (mod / dict)

Remainder / modulo for numeric `a` and `x`: the quotient is floored, so the result takes the sign of the modulus `x` and lies in `[0,x)` for positive `x` (`-5!7` is `2`, `5!-7` is `-2`), the same for floats (`-5.5!2` is `0.5`, not C's `fmod`). Dictionary-related forms of `!` are covered under [Dictionaries](#dictionaries).

```
  7!3
1
  7!3.0
1.0
```

A modulus of zero yields null — `7!0` is `0N`, `7.0!0` is `0n`. The remainder `a - x*floor(a%x)` is *indeterminate* at `x=0` (the quotient's infinity is multiplied by the zero modulus: `0*0i` has no value), unlike [`%`](#d-divide) and [`div`](#builtins), where the quotient itself diverges and the result is infinity.

```
  7!0
0N
  7.0!0
0n
  7%0
0i
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)

**Errors:** `type` / `int` when an operand is not an integer.

</details>

<a id="d-at-index"></a>
#### `a@x` (at / index)

Select from `a` at indices `x`. `x` is usually int indices (atom or vector).

```
  1 2 3@1
2
  1 2 3@0 2
1 3
```

<a id="nul-index"></a>
**`nul` is the identity *vector*, not the identity function.** `nul i` is `i` because indexing the identity vector at `i` yields `i` — not because `nul` passes its argument through. Everything follows from that one idea:

- An **integer** index (atom or vector, `i32` or `i64`) returns itself.
- A **symbol** index misses, as a lookup in something that holds nothing: `` nul `b `` is `nul`.
- An **empty** index gives `()`. So does `nul nul`, and its spellings `nul[]`, `nul[nul]` and `nul . ()`.
- Anything else — a char, a float, a dict, a lambda — is **not an index at all**: `type` error.

```
  nul 1
1
  nul 1 2 3
1 2 3
  nul[1]                   / brackets agree with juxtaposition
1
  nul `b                   / a symbol index misses
  nul ()
()
  nul nul
()
  nul "b"
type error
```

The other side, `x nul`, is the **elided index** — "all the elements of `x`":

```
  1 2 3 nul                / a vector's elements are itself
1 2 3
  d:.+(`a`b`c;1 2 3)
  d nul                    / a dict's elements are its values
1 2 3
  {y} nul                  / a function's, a projection
{y}[]
```

The two sides are different operations, so they do not compose into a law. Two consequences worth stating:

1. **A non-`nul` atom cannot be indexed by anything** — not by an integer, and not by `nul` or `()` either. `5 nul`, `5[nul]`, `5[]` and `1[2]` all raise `rank`. Only `nul` itself, being a vector, accepts an index.
2. **A path applies one level at a time**, as a path into any list. `nul . (i;j)` is `(nul[i])[j]`, i.e. `i[j]` — so `nul[1;2]` ranks out, and is *not* `nul 1 2`. A symbol level misses and the path goes on from `nul`: `` nul . `a`b `` is `nul`, and so is a path through a dict key that is not there, `` d . `nokey`b ``. An elided level takes each item, and `nul` has none: `nul[;2]` is `()`. A one-element path is a single index: `nul . ,1` is `1` and `` nul . ,`a `` is `nul`. The empty path `()` is the empty index, as it is [for a dict](#valence-dictionaries): `nul . ()` is `nul[]`, which is `()`.

A **symbol atom is a handle**: applying or indexing one derefs the variable of that name in the current scope. This is the read side of pass-by-reference (see [`@[x;i;f;y]` amend](#q-amend-at)), and it works through a symbol *value*, not just a literal.

```
  a:10 20 30
  `a 1           / deref and index
20
  `a[0 2]        / same, bracket form
10 30
  `a nul         / the whole value
10 20 30
  s:`a;s 1       / a symbol value derefs too
20
```

An **undefined** handle resolves to [`nul`](#nul-index), so `` `nosuch 1 `` and `` `nosuch[1] `` are both `1` rather than an error. Using one is a bug in the script, not in gk.

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)

**Errors:** `index` when out of range; `type` for a non-integer index.

</details>

<a id="d-find"></a>
#### `a?x` (find)

Membership / lookup: for a vector `a`, result is the index of each item of `x` in `a` (first occurrence), or length of `a` if not found (see implementation for full rules).

```
  1 2 3?2
1
  1 2 3?5
3
```

Find is **type-strict** — an item matches only a same-type element, so `1 2 3?2j`
and `1 2 3?2.0` both miss (return `3`). The same holds for [`in`](#builtins) and
[`lin`](#builtins). This is deliberate and differs from the comparison verbs
`= < >`, which widen and compare by *value* (`1 2 3=1 2 3j` is `1 1 1`).

With an **int or long atom** `a`, `?` is [`draw`](#random) instead: `a?x`
makes `a` random picks from `!x`, `a?-x` deals `a` distinct picks, `a?0`
draws floats in `(0,1)` and `a?f` draws floats in `(0,f)`. With a **list**
`x`, the picks are items of `x`, with replacement, and the result keeps the
list's type — sugar for `x a?#x`. Deal from a list stays `x a?-#x`.

```
  r:10?"abc"           / ten picks from a string, e.g. "acbacbcacb"
  (#r;4:r)             / ten of them, and still a string
10 -3
  &/r lin "abc"
1
  #3?`a`b`c            / three picks from a symbol vector
3
  0?"abc"
""
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)

**Errors:** none for find — returns `#a` (the count) when `x` is not found.
For the draw forms, `domain` for a negative or null count, `length` for a deal
larger than its range or a positive count on an empty list, `type` for a
dict or an atom that is not a draw range.

</details>

<a id="d-take-reshape"></a>
#### `a#x` (take / reshape)

Take first `a` items of `x`, or reshape `x` when `a` is an integer list (see examples in primitive table and implementation).

```
  3#1 2 3 4
1 2 3
  -2#1 2 3 4
3 4
  2 2#1 2 3 4
(1 2
 3 4)
```

**Inferred axis.** One axis of a 2-D reshape may be `0N` and is inferred
from the length: `0N k#x` makes rows of width `k` (row count inferred, the
last row ragged if `#x` is not a multiple), and `r 0N#x` makes exactly `r`
rows, split evenly. A bare `0N#x` returns `x` unchanged.

```
  0N 3#!7
(0 1 2
 3 4 5
 ,6)
  3 0N#!6
(0 1
 2 3
 4 5)
```

**Empty dims.** When `a` is empty, the result is the **prototype** of
`x`: its first element, or for an empty `x` the prototype atom of `x`'s
type — `0`, `0.0`, `0j`, `0.0e`, `" "`, `` ` `` (and nul for `()`):

```
  ()#"abc"
"a"
  ()#!0
0
  (0#0.0)#0#`
`
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)

**Errors:** `type` when the left argument `a` is not an integer.

</details>

<a id="d-drop-cut"></a>
#### `a_x` (drop / cut)

With an int atom `a`, drop the first `a` items of `x`. With an int vector of cut points, splits `x` (see examples).

```
  2_1 2 3 4
3 4
  2 4_!10
(2 3
 4 5 6 7 8 9)
```

With a **float atom** `a`, round each item of `x` to a multiple of `a` — down when `a` is positive, up when `a` is negative. Compare [`a round x`](#builtins), which rounds to the *nearest* multiple.

```
  2.0_7.3        / down to a multiple of 2.0
6.0
  -2.0_7.3       / up
8.0
  0.3_-1.0       / negative x rounds the same way
-1.2
  0.5_1 2 3      / i32 x is widened
1 2 3.0
  0.0_7.3        / a=0 is the identity
7.3
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)

A float `a` of `0n`, `0i` or `-0i` has no multiples, so the result is `0n`. `0n`, `+-0i` and `-0.0` in `x` are returned unchanged.

**Errors:** `type` when the left argument `a` is non-numeric.

</details>

<a id="d-power"></a>
#### `a^x` (power)

`a` raised to the power `x` (float result where needed).

```
  2^10
1024.0
  1 2^3 4
1 16.0
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)  
[Numeric Type Rules](#numeric-type-rules)

**Errors:** `domain` when a base is negative and its exponent is not a whole number (gk has no complex numbers); `type` when an operand is non-numeric; `length` when the vectors differ in length.

</details>

<a id="d-join"></a>
#### `a,x` (join)

Concatenate `a` and `x` (join lists/vectors).

```
  1 2,3 4
1 2 3 4
  (1;2),3
1 2 3
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)

**Errors:** none — operands of unlike type are joined into a list.

</details>

<a id="d-cast-pad"></a>
#### `a$x` (cast / pad)

Dyadic `$` pads, truncates, or reshapes strings when `a` is int; other cast combinations exist (see implementation).

```
  3$"ab"
" ab"
  6$"ab"
"    ab"
```

<details>
<summary>spec</summary>

[Dyadic Conformability](#dyadic-conformability)

**Errors:** `domain` for an unrecognized cast specifier (e.g. `` `zzz$5 ``).

</details>

### Monadic

<a id="m-flip"></a>
#### `+x` (flip)

Transposes a matrix.

```
  +(1 2;3 4)
(1 3
 2 4)
  +("asdf";"0123")
("a0"
 "s1"
 "d2"
 "f3")
```

Atoms expand to match the length of other rows:

```
  +(1 2;3;4 5)
(1 3 4
 2 3 5)
```

Noop for atoms and vectors.

```
  +1 2 3
1 2 3
  +5
5
```

<details>
<summary>spec</summary>

**Types:** list of equal-length lists → transposed list. Atoms pass through unchanged.

**Errors:** `length` when the rows have unequal length.

</details>

<a id="m-negate"></a>
#### `-x` (negate)

Arithmetic negation.

```
  -5
-5
  --5
5
```

Note: `-` before a number is a negative literal, not negate. Use a space:

```
  -1 2 3
-1 2 3
  - -1 2 3
1 -2 -3
```

Works on ints and floats; recurses into lists.

<details>
<summary>spec</summary>

[Numeric Type Rules](#numeric-type-rules)

**Errors:** `type` when `x` is non-numeric.

</details>

<a id="m-first"></a>
#### `*x` (first)

First item of `x`.

```
  *1 2 3
1
  *"asdf"
"a"
```

<details>
<summary>spec</summary>

**Types:** any.
- atom → `x` unchanged
- vector / list → first item
- empty vector → the type's fill element (`0`, `0.0`, `" "`)
- empty list `()` → `nul`

**Errors:** none — empty aggregates return the type fill or `nul`.

</details>

<a id="m-reciprocal"></a>
#### `%x` (reciprocal)

`1 % x` for numeric `x`.

```
  %4
0.25
  %1 2 4
1 0.5 0.25
```

<details>
<summary>spec</summary>

[Numeric Type Rules](#numeric-type-rules)

**Errors:** `type` when `x` is non-numeric.

</details>

<a id="m-where"></a>
#### `&x` (where)

Indices where boolean-ish `x` is non-zero (typically `1`).

```
  &1 0 1 0
0 2
```

<details>
<summary>spec</summary>

**Types:** non-negative int vector (or atom). Returns each index `i` repeated `x[i]` times, so a `0`/`1` mask yields the positions of the `1`s; `&n` on an atom gives `n` copies of `0`.

**Errors:** `type` when `x` is non-integer (char or float).

</details>

<a id="m-reverse"></a>
#### `|x` (reverse)

Reverse a vector (chars, ints, …).

```
  |1 2 3
3 2 1
  |"abc"
"cba"
```

<details>
<summary>spec</summary>

**Types:** vector or list → items in reverse order; atoms are returned unchanged. Reversal is top-level only — nested items are not themselves reversed.

**Errors:** none.

</details>

<a id="m-grade-up"></a>
#### `<x` (grade up)

Permutation indices that would sort `x` ascending.

```
  <3 1 2
1 2 0
```

<details>
<summary>spec</summary>

**Types:** numeric, char, or symbol vector (also a list of atoms). Returns an int vector of indices that would sort `x` ascending.

**Errors:** `rank` when `x` is an atom.

</details>

<a id="m-grade-down"></a>
#### `>x` (grade down)

Permutation indices that would sort `x` descending.

```
  >3 1 2
0 2 1
```

<details>
<summary>spec</summary>

**Types:** numeric, char, or symbol vector (also a list of atoms). Returns an int vector of indices that would sort `x` descending.

**Errors:** `rank` when `x` is an atom.

</details>

<a id="m-group"></a>
#### `=x` (group)

Group indices of equal items.

```
  =0 1 0 1
(0 2
 1 3)
```

<details>
<summary>spec</summary>

**Types:** numeric, char, or symbol vector. Returns a list of index-vectors, one per distinct value, in first-seen order.

**Errors:** `rank` when `x` is an atom.

</details>

<a id="m-not"></a>
#### `~x` (not)

Logical not on `0`/`1` ints (and related cases).

```
  ~0 1
1 0
```

<details>
<summary>spec</summary>

[Numeric Type Rules](#numeric-type-rules) for int boolean vectors.

**Errors:** `type` when `x` is non-numeric.

</details>

<a id="m-value"></a>
#### `. x` (value)

Evaluate a string of code, or apply when `x` has the shape `(f; args)` (see tutorial and IPC docs).

A string evaluates in the scope where `.` runs. Inside a lambda its locals are visible and
assignable, and a name it assigns becomes a local of that call: `{."a:1"}` means `{a:1}`, and
`{a:5; ."a+1"}` is 6.

```
  ."1+2"
3
  .(+;1 2)
3
```

**A space is required before a bareword name.** `.x` (tight, `x` an identifier) parses as a **dotted name** — a qualified / namespace reference — not value-of-`x`, so it raises `value`. Write `. x` to evaluate the variable. No space is needed before a string or `(`-expression, which are unambiguous (`."1+1"`, `.(f;args)` above). Same root cause as [`a . x` apply](#d-apply).

```
  x:"1+1"
  .x             / dotted name -> unbound
value error
.x
^
  . x            / value: evaluate x
2
```

<details>
<summary>spec</summary>

**Errors:** `value` when a name is undefined; `parse` on malformed code.

</details>

<a id="m-enumerate"></a>
#### `!x` (enumerate / odometer / keys)

With a non-negative int atom `x`, `0..x-1`. With a non-negative int vector,
the mixed-radix odometer whose rightmost coordinate changes fastest. With a
general list, `!` recurses. With a dict, key list.

```
  !5
0 1 2 3 4
  !2 3
(0 0 0 1 1 1
 0 1 2 0 1 2)
  !(2;3j)                 / a true mixed-type list: recurse
(0 1
 0 1 2j)
  d:.+(`a`b;1 2)
  !d
`a `b
```

<details>
<summary>spec</summary>

**Types:**
- non-negative int `n` → `0 1 … n-1` (`!0` is the empty int vector)
- non-negative int vector → one coordinate vector per input radix; int input
  produces int coordinates and long input produces long coordinates
- general list → recursive application to its items (`!()`, `!!0`, and
  `!0#0j` are all `()`)
- dictionary → its key list

Other types follow [Dictionaries](#dictionaries) and implementation rules.

**Errors:** `domain` when an integer count/radix is negative or an integer
sentinel; `wsfull` when the product of the radices cannot be represented or
is past the vector limit.

</details>

<a id="m-atom"></a>
#### `@x` (atom)

`1` if `x` is an atom, `0` if it is not (e.g. a vector).

```
  @1
1
  @1 2
0
```

<details>
<summary>spec</summary>

**Types:** any. Returns int `1` for atoms — including numbers, chars, symbols, and dictionaries — and `0` for vectors and lists (the empty list `()` is `0`).

**Errors:** none.

</details>

<a id="m-unique"></a>
#### `?x` (unique)

Unique items of `x` in first-seen order.

```
  ?1 2 1 3
1 2 3
```

<details>
<summary>spec</summary>

**Types:** vector or list. Returns the distinct items in first-seen order; works on numeric, char, and symbol vectors and on general lists.

**Errors:** none.

</details>

<a id="m-count"></a>
#### `#x` (count)

Number of items at the top level of `x`.

```
  #1 2 3
3
  #(1;2 3)
2
```

<details>
<summary>spec</summary>

**Types:** any. Number of top-level items: `1` for an atom — and a dictionary *is* an atom, so `#d` is `1` (count its entries with `#!d`) — the length for a vector or list. Empty aggregates return `0`. The result is an i64 (`j`) when the count reaches `2147483647` (`2^31-1`) — see [Big Vectors](#big-vectors).

**Errors:** none.

</details>

<a id="m-floor"></a>
#### `_x` (floor)

Floor for floats; truncates toward \(-\infty\). Also defined on ints.

```
  _3.7
3
  _-3.2
-4
```

<details>
<summary>spec</summary>

[Numeric Type Rules](#numeric-type-rules)

**Errors:** `type` when `x` is non-numeric.

</details>

<a id="m-shape"></a>
#### `^x` (shape)

Shape vector for nested `x` (length of top level, then row lengths where applicable).

```
  ^(1 2;3 4)
2 2
  ^1 2 3
,3
```

<details>
<summary>spec</summary>

**Types:** any. Returns an int vector of the regular leading dimensions: empty (`!0`) for an atom, `,n` for a vector, and one entry per nested level while the sub-lists stay rectangular — ragged levels are not measured.

**Errors:** none.

</details>

<a id="m-enlist"></a>
#### `,x` (enlist)

Wrap `x` as a length-1 list `,x`.

```
  ,1
,1
  ,1 2
,1 2
```

<details>
<summary>spec</summary>

**Types:** any. Wraps `x` in a length-1 aggregate: an atom becomes a one-element vector, a vector or list becomes a one-element list whose sole item is `x` (so `^,x` gains a leading `1`).

**Errors:** none.

</details>

<a id="m-string"></a>
#### `$x` (string from data)

Format `x` as a string (types vary; see implementation for full rules).

```
  $42
"42"
  $`ab
"ab"
```

<details>
<summary>spec</summary>

**Types:**
- atom (int / float / char / symbol) → its text as a char vector
- char vector → returned unchanged
- vector / list → list of formatted strings, item by item

See also dyadic [`a$x` cast / pad](#d-cast-pad) for width formatting.

**Errors:** none.

</details>

### Triadic

<a id="t-amend-at"></a>
#### `@[x;i;f]` (amend)

Amend `x` at index `i` by applying monadic `f` to the item(s) there, returning the modified `x`.

```
  @[1 2 3 4;1 3;-]
1 -2 3 -4
  @[1 2 3 4;1;10+]
1 12 3 4
```

If `x` is a symbol naming a variable, the amend is applied **by reference** — the variable is updated in place and the symbol is returned.

```
  a:1 2 3 4
  @[`a;1;10+]
`a
  a
1 12 3 4
```

The symbol can be a name or a path, relative or absolute (`` `a ``, `` `d.a ``, `` `.k.d.a ``), and the result is the same in each case: the amend on the variable's value, assigned back to that name. A name that does not exist is created, with the directories on its path, starting from [`nul`](#nul-index); a value that another variable or an argument also holds is not changed for them. The same holds for `.[x;i;f]` and the tetradic forms.

```
  .[`.k.q.r;();:;9]         / makes q, then q.r
`.k.q.r
  q.r
9
  v:1 2 3;w:v
  .[`.k.v;();,;4]
`.k.v
  (v;w)
(1 2 3 4
 1 2 3)
```

An assignment that cannot be made is an error: a symbol whose text is not a name (`` .[`"1d";();:;5] `` is `domain`), a reserved name, or replacing the current directory or one of its parents (their keys can be amended, `` .[`.k;`a;:;5] ``). With a function behind the handle, `` @[`f;x;:] `` is the [error trap](#error-trapping) of `f x`; it assigns nothing.

As the target of an amend, [`nul`](#nul-index) is the empty dict, at every level of a path. A name that does not exist reads as `nul`, so amending keys into one builds the dict, with `@`, with `.` and with indexed assignment alike:

```
  @[nul;`a;:;1]
.,(`a;1;)
  .[`u;`p`q;:;5]            / u does not exist
`u
  u
.,(`p
   .,(`q;5;)
   )
  w[`a;`b]:1                / nor does w
  w.a.b
1
```

A key that is not there yet is `nul` to `f` (`` .[d;`new;,;9] `` stores `(nul;9)`). A target that comes out with nothing put in is still `nul`: `@[nul;();:;9]` is `nul`. A key is made by what is put under it, so a path that reaches nothing there leaves it out: `` .[.();(`b`c;);-] `` is `.()`. Any other index is an index into an empty dict, so `.[nul;0;:;9]` is a `type` error. This is the one place the amend parts from the [read](#nul-index): `nul . 0` is `0`, but an integer item of `nul` cannot be replaced.

To **replace** rather than transform, use the [tetradic form](#q-amend-at) with `:` as `f`.

<details>
<summary>spec</summary>

`i` is an index (atom or vector) into `x`; `f` is applied to each selected item.

The 3-arg shape `@[f;x;:]` — third argument `:` — is **trap**, not amend; see [Error Trapping](#error-trapping).

**Errors:** `type` when `i` is not an integer index (a float, real, char or
symbol); `index` when `i` is out of range; whatever error `f` raises.

</details>

<a id="t-amend-dot"></a>
#### `.[x;i;f]` (amend at depth)

Like [`@[x;i;f]`](#t-amend-at), but `i` is a **path** — one index per nesting level — so `f` is applied deep in `x`.

```
  .[(1 2;3 4);0 1;-]
(1 -2
 3 4)
```

By-reference (`` .[`a;…] ``) works as with `@`. The trap form `.[f;x;:]` is covered under [Error Trapping](#error-trapping).

<details>
<summary>spec</summary>

Item `k` of the path `i` indexes level `k` of `x`.

**Errors:** `index` for an out-of-range path step; whatever error `f` raises.

</details>

<a id="t-slide"></a>
#### `_[n;f;x]` (slide)

Apply dyadic `f` to a **sliding pair** of items from `x`. The integer `n` controls the pairing:

- `|n|` is the **stride** between successive pairs — `1` gives overlapping adjacent pairs, `2` non-overlapping pairs, larger values skip `|n|-1` items between pairs.
- The **sign** of `n` sets argument order: positive passes the pair as `(earlier; later)`, negative as `(later; earlier)`.

```
  _[1;,;"abcd"]            / overlapping pairs
("ab"
 "bc"
 "cd")
  _[2;,;"abcd"]            / non-overlapping
("ab"
 "cd")
  _[3;,;"abcdefghijk"]     / stride 3
("ab"
 "de"
 "gh"
 "jk")
  _[-1;,;"abcd"]           / reversed order
("ba"
 "cb"
 "dc")
```

`_[-1;f;x]` is k3's each-prior `f': x`; slide is the primitive cousin of the [eachprior](#adv-eachprior) builtin.

<details>
<summary>spec</summary>

The window is always **two** items wide — the pair `x[k·s]`, `x[k·s+1]` for stride `s = |n|` — so `f` must be dyadic.

`#x` must satisfy `(m-1)·|n| + 2 = #x` for some integer `m ≥ 1`: the strided pairs must tile `x` with no ragged tail.  A vector too short to form even one pair (`#x < 2`) yields **`()`** — zero windows — for every stride.

**Errors:** `length` when the stride leaves a partial pair at the end; `valence` when `f` is not dyadic; `type` for a non-integer `n`.

</details>

### Tetradic

<a id="q-amend-at"></a>
#### `@[x;i;f;y]` (amend)

Amend `x` at index `i` by applying **dyadic** `f` with right argument `y` — each selected item becomes `item f y`. With `:` (assign) as `f`, this is plain **replacement**.

```
  @[1 2 3 4;1 3;+;10]
1 12 3 14
  @[1 2 3 4;1 3;:;99]      / replace
1 99 3 99
```

By reference: `` @[`a;i;f;y] `` updates the named variable in place.

<details>
<summary>spec</summary>

`y` conforms to `i` — one value per selected item, or a scalar broadcast across them. `:` as `f` assigns (replace); any other dyad transforms.

**Errors:** `type` when `i` is not an integer index (a float, real, char or
symbol); `index` when `i` is out of range; `length` when `y` does not conform
to `i`; whatever error `f` raises.

</details>

<a id="q-amend-dot"></a>
#### `.[x;i;f;y]` (amend at depth)

Like [`@[x;i;f;y]`](#q-amend-at), but `i` is a path descending into nested `x` (see [`.[x;i;f]`](#t-amend-dot)).

```
  .[(1 2;3 4);0 1;+;100]
(1 102
 3 4)
  .[(1 2;3 4);0 1;:;99]
(1 99
 3 4)
```

<details>
<summary>spec</summary>

Path semantics as in [`.[x;i;f]`](#t-amend-dot); the `:`-for-replace rule matches `@`.

**Errors:** `index` for a bad path step; `length` when `y` does not conform; whatever error `f` raises.

</details>

---

<h2 id="adverbs">Adverbs</h2>

An adverb modifies a verb, creating a new verb.
```
  f:,'   / join-each
  f
,'
  "abc" f "012"
("a0"
 "b1"
 "c2")
```

A modified verb may have adverbs itself.
```
  f/    / join-each-eachright
,'/
  "abc" f/ "012"
(("a0"
  "b0"
  "c0")
 ("a1"
  "b1"
  "c1")
 ("a2"
  "b2"
  "c2"))
```

gk has three adverbs: `' / \`.
`'` is always *each*. `/` and `\` have different modes depending on the valence of the verb and how the derived verb is applied.

<h3 id="adv-each">each <code>f'x</code></h3>

Apply a monadic `f` to each item of `x`.

```
  #'("ab";"cde")
2 3
```

<h3 id="adv-each-dyad">each <code>x f'y</code></h3>

Apply a dyadic `f` to each pair of `x` and `y` (which must conform; an atom
broadcasts).

```
  "ab",'"cd"
("ac"
 "bd")
```

<h3 id="adv-each-multi">each <code>f'[x;y;z]</code></h3>

Apply `f` across N conforming lists, N = valence of `f`.

```
  {x,y,z}'["ab";"cd";"ef"]
("ace"
 "bdf")
```

<h3 id="adv-scanm">scanm <code>f\x</code></h3>

Iterate a monadic `f` from `x`, keeping every value, until it reaches a fixed
point (or a previous value recurs).

```
  {_x%2}\100
100 50 25 12 6 3 1 0
```

<h3 id="adv-do-scan">do <code>n f\x</code></h3>

Apply a monadic `f` to `x` `n` times (`n` a non-negative int), keeping each step.

```
  5{x+1}\0
0 1 2 3 4 5
```

<h3 id="adv-while-scan">while <code>b f\x</code></h3>

Apply a monadic `f` while the monadic predicate `b` holds, keeping each step.
Iteration continues until `b`'s result matches `0` or `0j`; a non-integer
result (`0.0`, a symbol, ...) matches neither, so it keeps the loop going.

```
  {x<10}{x+1}\0
0 1 2 3 4 5 6 7 8 9 10
```

<h3 id="adv-eachleft">eachleft <code>x f\y</code></h3>

Apply a dyadic `f` to each item of `x` with all of `y` — `f[item;y]`.

```
  "ab",\"cd"
("acd"
 "bcd")
```

<h3 id="adv-scand">scand <code>f\x</code></h3>

Running fold of a dyadic `f` over `x` — like `f/x` but keeping every step.

```
  ,\"abc"
("a";"ab";"abc")
```

<h3 id="adv-scan">scan <code>f\[x;y;…]</code></h3>

Seeded scan for a verb of valence ≥3 (see [over](#adv-over)), keeping each
accumulator.

```
  {[a;b;c]a+b+c}\[0;1 2 3;10]
0 11 23 36
```

<h3 id="adv-overm">overm <code>f/x</code></h3>

Iterate a monadic `f` from `x` to a fixed point; result is the final value.

```
  {_x%2}/100
0
```

<h3 id="adv-do-over">do <code>n f/x</code></h3>

Apply a monadic `f` to `x` `n` times; result is the final value.

```
  5{x+1}/0
5
```

<h3 id="adv-while-over">while <code>b f/x</code></h3>

Apply a monadic `f` while the monadic predicate `b` holds; result is the final
value. Iteration continues until `b`'s result matches `0` or `0j`; a
non-integer result (`0.0`, a symbol, ...) matches neither, so it keeps the
loop going.

```
  {x<100}{x*2}/1
128
```

<h3 id="adv-eachright">eachright <code>x f/y</code></h3>

Apply a dyadic `f` to all of `x` with each item of `y` — `f[x;item]`.

```
  "ab",/"cd"
("abc"
 "abd")
```

<h3 id="adv-overd">overd <code>f/x</code></h3>

Fold a dyadic `f` over `x`, left to right.

```
  ,/("ab";"cd";"ef")
"abcdef"
```

A one-item list folds to `*x` and `f` is **never applied** — the item
keeps its type (`%/,-19` is `-19`, not `-19.0`). An empty `x` yields the
identity element for `+` `*` `&` `|` and a `length` error for every other
verb. For `+` and `*` the identity is `0` / `1` in the element type. For
`&` and `|` it depends on the type: an empty **i32** vector gives the
boolean identities `1` / `0` (k3-compatible — `&`/`|` double as and/or),
while the wider types give the extrema — `&/0#0j` is `0Ij`, `&/0#0.0` is
`0i`, `|/0#0.0` is `-0i` (and the f32 equivalents).

<h3 id="adv-over">over <code>f/[x;y;…]</code></h3>

Seeded fold for a verb of valence ≥3: `x` seeds the accumulator, the rest
conform — vectors iterate in lockstep, atoms broadcast as per-step constants.

```
  {[a;b;c]a+b+c}/[0;1 2 3;10]
36
```

<h3 id="adv-eachprior">eachprior <code>ep[f;x]</code></h3>

Apply a dyadic `f` to each adjacent pair of `x`, giving a result one shorter
than `x`.

```
  ep[-]1 2 3 4 5
1 1 1 1
  ep[,]"abc"
("ba"
 "cb")
```

<h3 id="adv-notes">notes</h3>

**Primitives default to their dyad** in adverb context, so `+/` is `overd`
(plus-fold), not flip-over. To iterate a primitive's *monad* — for `overm`,
`do`, or `while` — wrap it in a lambda: `3{|x}/1 2 3 4` reverses three times.

**do / while** read the left argument to pick the mode when `f` is monadic:
a non-negative int is `do`, a monadic predicate is `while`. The infix and
bracket spellings are the same (`a f/x` is `f/[a;x]`). A negative count is a
`domain` error; a controller that is neither an int nor a monad is `type`; the
wrong number of arguments for `f`'s valence is `valence`. The predicate loop
runs until `b`'s result matches `0` or `0j` (a non-integer result matches
neither and keeps looping), unlike `if`/`do`/`while`/`:[]` conditions, which
must be an int or long.

**Projection** — an empty bracket slot projects, like any application:

```
  g:{,x}/[5;]   / fix the count, supply the value later
  g 0
,,,,,0
```

**Held with its left argument** — `g:10{x+y}/` is the verb with its left
argument in place, and it applies as the infix spelling does: the verb's
valence picks the mode, so `g 2 3` is `10{x+y}/2 3` (eachright) while
`h:5{x+1}/` then `h 0` is the `do`.

**Held as a value** — an adverbed verb saved to a name, passed as an argument
or parenthesised is still that verb, and every way of applying it means what
the inline spelling means. With `h:+/`, each of `h[a;x]`, `a h x` and
`.[h;(a;x)]` is `a+/x`; `h x` and `h[x]` are `+/x`; `h[a;]` is the projection
`+/[a;]`. The verb under the adverb may be anything that applies — a lambda,
a projection, a builtin, a composition, a primitive with its left operand, a
list or a dictionary — and the derived verb prints with the parentheses it
needs to read back: `(floor sqrt)\`, `(10-)\`, `2(1 2 0)/`.

```
  h:+/
  h[1 2;10 20]
(11 12
 21 22)
  c:floor sqrt
  h:c\
  h 16.0
16 4 2 1.0
  h[2;16.0]
16 4 2.0
  h
(floor sqrt)\
```

**Through a further adverb** — a count or a test for a monad is still read
when more adverbs follow the over or scan: `2 f\'x` is `2 f\x` for each item
of `x`.

```
  2{x*2}\'1 5
(1 2 4
 5 10 20)
  {x<9}{x*2}\'1 5
(1 2 4 8 16
 5 10)
```

**A list as the verb** — a list is a monad of its index, so `/` and `\`
iterate by indexing: `v/x` and `v\x` follow `x`, `v[x]`, `v[v[x]]`, … to a
fixed point. A dictionary iterates the same way, through its keys. As for a monadic function, an int on the left is a count and a
monadic predicate is a while condition (`n v/x` is `v/[n;x]`). Any other left
value is not a controller: `l v/x` indexes `l` by the result.

```
  p:0 0 1 2 2   / parent of each node
  p\4
4 2 1 0
  2 p/4
1
  2 p\4
4 2 1
  {x>1}p\4
4 2 1
```

**Dyadic over/scan** — there is no two-argument `f/[acc;list]` fold (that
spelling is `eachright`); express it with an ignored third argument:
`{z;x,y}/["";"asdf";nul]` gives `"asdf"` (see [doc/digraphs.md](digraphs.md)).

## Indexing

```
  a:1 2 3 4 5
  a@2          / index
3
  a[2]         / same
3
  a@1 3        / multiple indices
2 4
  a[1 3]       / same
2 4
```

### Index at Depth

```
  m:(1 2 3;4 5 6)
  m[0;1]       / row 0, col 1
2
  m[;1]        / all rows, col 1
2 5
  m[1][0]      / one step at a time
4
  (|m)[0][1]   / behind any parenthesised value
5
```

### Dictionary Indexing

```
  d.a:1 2 3
  d.b:4 5 6
  d[`a]        / by key
1 2 3
  d[;1]        / index each value
2 5
```

---

## Assignment

```
  a:1 2 3      / simple assign
  a[1]:99      / indexed assign
  a
1 99 3
  a+:1         / modify in place
  a
2 100 4
```

An indexed assignment expression returns the selected region after the write,
not necessarily the right-hand value. This makes broadcast and repeated-index
effects visible in the result, and applies equally to `:`, `::`, and compound
forms such as `+:` and `,:`.  Like any assignment it does not echo at the
prompt; the value is observable where the assignment is embedded in a larger
expression or ends a function body.

```
  a:!5
  r:a[1 2]:9   / value context: the selected region after the write
  r
9 9
  a
0 9 9 3 4
```

The index must be one the target can take: a symbol index on a vector is a
`type` error (`a[`x]:5`), and nothing is assigned. On a name that does not
exist yet, a symbol index builds a dict: see [amend](#t-amend-at).

### Quiet Values

The value of an assignment is *quiet*: the prompt does not echo it, but it is
an ordinary value in every other way.  Quietness travels with the value through
anything that passes it along unchanged -- a lambda's return (on every call
spelling), the branch a `$[...]` selects, an eval, a parenthesised expression --
so none of these echo either, while the value is there to be used.  Anything
that computes a new value from it is loud and echoes as usual: a verb or an
adverb applied to it, a list built from it, an amend.

```
  {a:1}`           / quiet: the body ends in an assignment
  r:{a:2}`
  r
2
  $[1;a:3;0]       / quiet: the selected branch is an assignment
  ."a:4"           / quiet: the text ends in an assignment
  r:."a:5"
  r
5
  (a:6)            / quiet: parens pass the value along
  1+(a:6)          / loud: a new value
7
  f:{a:x}
  (f 1)+1
2
  f'1 2            / loud: an adverb builds a new list
1 2
```

### Global Assignment

```
  f:{a::1}     / assign to global from function
```

---

<h2 id="dictionaries">Dictionaries</h2>

A dictionary is a map of symbols to values.

Keys are **names**: a letter followed by letters or digits — one segment, no
dots, not empty, and no underscores (`_` is the drop verb, so `a_b` is `a _ b`;
see [doc/k3.md](k3.md)). That is exactly what the lexer reads as a bare name, so
every key can be written `d.key` and prints bare. A symbol that is not a name
(`` `"a b" ``, `` `$"a-b" ``, `` `$"a_b" ``, `` `a.b ``, `` ` ``) is a `domain`
error wherever a key enters a
dict: `` d[`"a b"]:1 ``, `` @[`d;`"a b";:;1] ``, the make-dict verb
``.+(`"a b"`c;1 2)`` or ``.,(`"a b";1;)``, a dict arriving through `db`, and the
[C API](#link-object-code)'s `gk_dset`/`gk_dict`. Such a key would be a point on
the k-tree that no name can reach — and, where keys name columns on disk, a file
no name can open.

### Creation

```
  d:.()            / empty
  d.a:1; d.b:2     / dot syntax
  d[`c]:3          / bracket syntax
  !d               / keys
`a `b `c
  d[]              / values
1 2 3
```

### Access

```
  d:.();d.a:1;d.b:2
  d.a              / dot
1
  d@`a             / at
1
  d[`a]            / bracket
1
  d[`a`b]          / multiple keys
1 2
```

### Update

```
  d:.();d.a:1;d.b:2;d[`c]:3
  d.a:10           / single
  d[`b`c]:20 30    / multiple
```

### Performance

Lookup and update are hash-indexed: at 32 keys and up a dict carries a side
table over its keys, so `` d[`k] ``, `` d[`k]:v ``, and `` @[`d;`k;:;v] `` are
O(1) and a dict works as a memo table or hash map at 100k+ keys.  Smaller
dicts stay on a plain linear scan, which is faster at that size.  Insertion
order is preserved throughout (`!d`, print, serialization), and duplicate
keys — constructible with ``.+(`a`b`c`c;1 2 3 4)`` — keep **first-wins**
lookup: `d.c` reads (and `` d[`c]:x `` writes) the first `c` entry.

### Dimensional Indexing

Dictionaries can be indexed along multiple dimensions.

```
  d:.+(`a`b`c;(0 1 2;3 4 5;6 7 8))
  d[`b;1]
4
```

### Elided Index Dimension

An elided index is the same as the entire index.
```
  d:.+(`a`b`c;(0 1 2;3 4 5;6 7 8))
  d[;1]
1 4 7
  d[;]
(0 1 2
 3 4 5
 6 7 8)
```

---

## Functions (Lambdas)

Can have up to three implicit params: `x` `y` `z`.

```
  f:{x+y+z}    / implicit x,y,z
  f[1;2;3]
6
  f:{[x;y]x+y} / explicit params (same slots as implicit x,y)
  f[2;3]
5
```

### Closures

If a function returns a locally defined function, it is returned as a closure.

```
  f:{i:0;{i+:1;i}}
  g:f`
  h:f`
  g`
1
  g`
2
  h`
1
  h`
2
```

If a function returns a dictionary of functions, any locally defined functions in the dictionary share a closure.

```
  f:{i:j:0;r.inci:{(i+:1;j)};r.incj:{(i;j+:1)};r}
  g:f`
  g.inci`
1 0
  g.inci`
2 0
  g.incj`
2 1
  g.incj`
2 2
```

A captured local function sees the other locals of its frame — including itself
and other local functions — so local recursion, mutual recursion, and a sibling
reached through the returned closure all work:

```
  {c:5;f:{c*x};{f x}}[]3           / a sibling via an inner closure
15
  {f:{$[x<1;0;x+f x-1]};{f x}}[]4  / f recurses
10
  {f:{x*2};g:{f x};{g x}}[]5       / mutual siblings
10
  {c:5;f:{c*x+y};g:f 1;{g x}}[]2   / a projected sibling
15
  {c:1;g:{x y};h:{c+x};g[h]}[]3    / captured in a projection's held args
4
  (*{c:5;f:{c*x};,f}[])3           / returned inside a list
15
```

A closure escapes in any returned shape — bare, projected, adverbed, in a
verb train, in a dictionary, or nested in a list. This holds across
`bd`/`db` (and therefore IPC): a deserialized closure recurses and reaches
its siblings exactly like a live one.

---

## Valence

<a id="valence-what"></a>
### What is Valence?

Valence is the number of parameters a function expects. 

```
  val {x}
1
  val {x,y}
2
  val {x,y,z}
3
  val {[x;y;z;u;v]x,y,z,u,v}
5
```

If a function is called with fewer than the required number of parameters, the result is a projection.
This is a rule about functions of fixed valence: lambdas, builtins and predefined functions.
Primitives, derived verbs (`+/`), trains and file verbs are ambivalent, so a bracket call
that fills every slot simply applies them: `#[x]` is `#x`, `-[5]` is `-5`, `+/[x]` is the sum.
To project one, leave a hole: `#[x;]` fixes the left argument, `#[;2]` the right.
A primitive with its left operand and nothing to its right is that same projection,
whatever the operand is written as: `2+`, `(f 1)+` and `f[1]+` alike. The primitive may carry
adverbs (`f[1]+/` is `1+/`).
```
  f:{x,y,z}
  val f
3
  g:f[1;2]
  g
{x,y,z}[1;2]
  val g
1
  g 3
1 2 3
```

If a function is called with more than the required number of parameters, the result is a valence error.
```
  {x}[1;2]
valence error
{x}[1;2]
^
>
```

An empty slot counts as a parameter position, so `{x+y}[;;1]` (three slots for two parameters) is a valence error too, not a projection. A function that names no parameter has valence one ([below](#valence-zero)): `{1}[1;2]`, `{1}[;1]` and `@[v;i;{1};y]`, which calls its function with two arguments, are valence errors.

<a id="valence-zero"></a>
### Valence Zero?

So, what is the valence of `{1}`? It doesn't reference any parameters, so we might be tempted to say its valence is zero. However, there are a couple of problems with that.

1. What is the function's domain if its valence is zero?
2. What is the syntax to execute a valence zero function?

gk takes the position that there is no such thing as a valence zero function. All functions have at least a valence of one (the one parameter may be ignored).

It's arguable that `{1}[]` is an answer to (2), but gk takes the position that `[]` is not empty, but rather the same as `[nul]`.

The reason for this is to be consistent with prototypes.

<a id="valence-prototypes"></a>
### Prototypes

Every empty vector has a prototype—a default atom for its type. The prototype is what you get when you take the first element of an empty vector.

```
  nul~*()
1
  *0#0
0
  *0#0.0
0.0
  *0#""
" "
  *0#`
`
```

<a id="valence-empty"></a>
### Applying Functions to Empty Vectors

gk's rule: **applying a function to an empty vector passes the prototype**.

```
f . v   ≡   f[*v]
```

For any empty vector `v`, `f . v` is equivalent to applying `f` to the prototype of `v`.

```
f . ()      ≡   f[*()]      ≡   f[nul]   ≡   f@nul   ≡   f nul
f . 0#0     ≡   f[*0#0]     ≡   f[0]     ≡   f@0     ≡   f 0
f . 0#0.0   ≡   f[*0#0.0]   ≡   f[0.0]   ≡   f@0.0   ≡   f 0.0
f . ""      ≡   f[*""]      ≡   f[" "]   ≡   f@" "   ≡   f " "
f . 0#`     ≡   f[*0#`]     ≡   f[`]     ≡   f@`     ≡   f `
```

This is consistent with how the same operations work with a vector of one element.
```
f . ,1      ≡   f[*,1]      ≡   f[1]     ≡   f@1     ≡   f 1
```

<a id="valence-empty-brackets"></a>
### Why `[]` Passes `nul`

With this model, `[]` is not a special case—it's just the general instance of the rule:

- `f[]` is `f . ()`
- `f . ()` is `f[*()]`
- `*()` is `nul`
- therefore `f[]` is `f[nul]`

This explains why `{x}[]` returns `nul` rather than being a projection:

```
  nul~{x}[]
1
  {1,x}[]
(1;)
```

The function executes with `x` bound to `nul` (the prototype of `()`), not with `x` unbound.

<a id="valence-minimum"></a>
### Minimum Valence is 1

Since there's no way to invoke a function without providing *some* argument, the minimum valence is 1:

```
  val {5}
1
  val {x}
1
```

Under this model, `{5}` is not a nullary function—it's a unary function that ignores its argument. It maps any input to 5. This aligns with how constant functions work in mathematics, where f(x) = 5 is still a function of one variable.

<a id="valence-dictionaries"></a>
### Dictionaries

Dictionaries are similar to functions. They can be thought of as a function with an explicit domain/range map, instead of a computed one. So, the same rule applies to dictionaries.

```
  d:.+(`a`b`c;1 2 3)
  d[]
1 2 3
  d[nul]
1 2 3
  d . ()
1 2 3
  d[*()]
1 2 3
```

All four are equivalent: `d[]`, `d[nul]`, `d . ()`, and `d[*()]` all pass `nul`, which returns all values from the dictionary.

<a id="valence-summary"></a>
### Summary

gk's position:

- every empty vector has a prototype, `*v`
- `f . v` where `v` is empty passes the prototype: `f . v ≡ f[*v]`
- `f[]` is equivalent to `f . ()`, so `f[]` passes `nul`
- therefore every function has valence ≥ 1
- `{5}` is a function that maps any input to 5

Note: `f[]` is not the same as `f[()]`. The latter passes the empty list itself as an argument.

Other k implementations may take different approaches, and it may be possible to construct other consistent models.

---

<h2 id="compositions">Compositions</h2>

Two rules govern how function values combine:

1. **Application treats functions as nouns, always.**  In every application
   context — brackets, `@`, `.`, indexing, adverbs — a function value is an
   ordinary argument: `{x}[f]` returns `f`'s value, `{x}'v` maps over a list
   leaving its function elements alone.
2. **Juxtaposition composes verb-class values.**  Writing one function next
   to a verb-class value builds a composition: the rightmost member receives
   the arguments (and determines the valence, see [Valence](#valence)), and
   every member before it applies monadically to the result.

```
  q:{x}(<2+)
  val q
1
  q 1 2 3
0 1 2
  {x}'(1;2.0;2+;`a)
(1;2.0;2+;`a)
  {x}[2+]
2+
```

A composition means the same thing spelled with a parenthesized value or
through a name — parentheses and naming are transparent:

```
  {x}(2+)
{x}2+
  g:(2+)
  {x} g
{x}2+
  c:(<2+)
  ({x}(<2+))~{x} c
1
```

A *bare* inline spelling is train syntax instead, where a dyad-capable verb
between two operands binds the left one as its argument (the K3 reading):
`{x}<2+` is `<` with `{x}` bound on the left (a type error when applied),
while `{x}(<2+)` is the composition — the parentheses close the value.
The left operand may be written any way: `1+-`, `(f 1)+-` and `f[1]+-` are
the same train, and an application that returns a function is bound like the
lambda above.

A verb with no dyadic form — a builtin monad such as `abs` — has no left
argument to bind. The operand before it is a member of the train instead,
applied to what the members after it return, so the train called on `x` gives
what the same text gives with `x` written after it. The operand may be any
value: a function is applied, a list is indexed.

```
  {x*2} abs floor -1.2
4.0
  c:{x*2} abs floor
  c
{x*2}abs floor
  c -1.2
4.0
  v:10 20 30
  v abs -1
20
  (v abs) -1
20
```

The same holds for any train whose first verb has no left slot open: one that
already holds its left operand (`1-`), or a bracket projection (`-[1;]`). An
operand before it is a member, not a second left argument. Only a bare verb
still waiting for its left operand binds it (`v - abs` is `v-` then `abs`).

```
  c:v 1 - abs
  c
(10 20 30)1-abs
  c 1
10
  v 1 - abs 1
10
  (v -[1;] abs) 1
10
```

<a id="compositions-rule"></a>
### Juxtaposition Rule

Not every function value composes: lambdas held as values are **nouns**, so a
function to their left applies to them instead (`,{x+y}` enlists the lambda,
`{x} g` returns `g`'s value). The full rule, by the kind of the value on the
right:

| value on the right             | after a verb (`<v`)     | after a lambda (`{x} v`) |
|--------------------------------|-------------------------|--------------------------|
| projection `(2+)`              | composes                | composes                 |
| composition `(<2+)`            | composes                | composes                 |
| derived verb `(+/)`            | composes                | left-binds: the lambda becomes the seed / do-while controller (`{b}f/x`) |
| bracket projection `+[;2]`     | composes                | noun — the lambda applies |
| primitive / builtin (`f:+`)    | noun — the verb applies | composes                 |
| lambda / lambda projection     | noun — the verb applies | noun — the lambda applies |

Because compositions are ordinary values, building one in a loop grows it
without bound — `do[n;f:{x} f]` wraps one layer per iteration, exactly like
`do[n;f:(1;f)]` nests a list. A value too deep to display is elided with
`...` at the prompt (the display is lossy, like `\p` precision); `5:` of it
raises a stack error instead — a program reading a display must never get a
string that re-parses to a different function.

<a id="compositions-apply"></a>
### Application Spellings

When the operand would compose and application is wanted instead, apply
explicitly:

```
  f:+
  {x} f        / composes
{x}+
  {x}[f]       / applies
+
  {x}@f
+
  {x} . ,f
+
```

<a id="compositions-k3"></a>
### Divergence from K3

This is a deliberate extension. K3 forms trains only from bare inline
spellings; once a function value is parenthesized or saved to a name, K3
treats it as a noun on the right of a juxtaposition (`*(+)` is `+`,
`{x} f` applies), so `<2+`, `<(2+)`, and `g:(2+);<g` mean three different
things there — and K3's projection display collides with its train spelling
(`(2+),` prints as `2+,`, which re-parses as a different function). gk trades
that position-dependence for the uniform rule above, and parenthesizes
displays (`(2+),`) so they round-trip.

---

## Builtins

### Math

| Builtin | Description | Example |
|---------|-------------|---------|
| `abs x` | absolute value | `abs -5` → `5` |
| `sqrt x` | square root | `sqrt 4` → `2.0` |
| `sqr x` | square | `sqr 3` → `9.0` |
| `exp x` | e^x | `exp 1` → `2.718...` |
| `log x` | natural log | `log 2.718` → `1.0` |
| `floor x` | floor (float result; cf. the verb `_x`, which returns int) | `floor 3.7` → `3.0` |
| `ceil x` | ceiling (float result) | `ceil 3.2` → `4.0` |
| `sin x` | sine | `sin 0` → `0.0` |
| `cos x` | cosine | `cos 0` → `1.0` |
| `tan x` | tangent | `tan 0` → `0.0` |
| `asin x` | arc sine | |
| `acos x` | arc cosine | |
| `atan x` | arc tangent | |
| `atan2[a;x]` | atan2 | |
| `sinh x` `cosh x` `tanh x` | hyperbolic sine/cosine/tangent | `sinh 0` → `0.0` |
| `erf x` `erfc x` | error function / complement | `erf 0` → `0.0` |
| `gamma x` `lgamma x` | gamma / log-gamma | `gamma 5` → `24.0` |
| `rint x` | round to nearest even whole | `rint 2.5` → `2.0` |
| `trunc x` | truncate toward zero | `trunc 2.7` → `2.0` |
| `a round x` | round `x` to the nearest multiple of `a` | `2 round 3.14159` → `4.0` |
| `a dot x` | dot product | `1 2 3 dot 4 5 6` → `32` |
| `mag x` | vector magnitude (Euclidean norm) | `mag 3 4.0` → `5.0` |
| `a choose x` | binomial coefficient | `5 choose 2` → `10.0` |

### Bitwise and Integer

| Builtin | Description | Example |
|---------|-------------|---------|
| `a div x` | integer division | `7 div 2` → `3` |
| `a and x` | bitwise and | `12 and 10` → `8` |
| `a or x` | bitwise or | `12 or 3` → `15` |
| `a xor x` | bitwise xor | `12 xor 10` → `6` |
| `not x` | bitwise complement | `not 0` → `-1` |
| `a shift x` | shift `a` left by `x` bits (negative `x` shifts right) | `1 shift 8` → `256` |
| `a rot x` | bitwise rotate of `a` by `x` bits | `1 rot 40j` → `1099511627776j` |

### Number Theory

| Builtin | Description | Example |
|---------|-------------|---------|
| `prime x` | is `x` prime? | `prime 7` → `1` |
| `factor x` | prime factorization | `factor 12` → `2 2 3` |
| `gcd[a;x]` | greatest common divisor | `gcd[12;18]` → `6` |
| `lcm[a;x]` | least common multiple | `lcm[4;6]` → `12` |
| `modinv[a;m]` | modular inverse of `a` mod `m` | `modinv[3;7]` → `5` |

### String

| Builtin | Description | Example |
|---------|-------------|---------|
| `ic x` | char to int | `ic"A"` → `65` |
| `ci x` | int to char | `ci 65` → `"A"` |
| `ss[a;x]` | string/symbol search — start indices of `x` in `a`, which may be a string, a symbol, or a list of either (`x` may use `?[^-]`) | `ss["abcabc";"bc"]` → `1 4` |
| `sm[a;x]` | string match (glob `*?[^-]`) | |
| `ssr[a;x;y]` | search `a` for `x`, replace with `y` (`y` may be a function) | |

### List

| Builtin | Description | Example |
|---------|-------------|---------|
| `a at x` | index `a` at `x`, null for out-of-range | `1 2 3 at 0 5` → `1 0N` |
| `a in x` | `1` if `a` is an item of `x`, else `0` | `2 in 1 2 3` → `1` |
| `a lin x` | element-wise `in` — for each item of `a` | `2 4 lin 1 2 3` → `1 0` |
| `a bin x` | binary search: count of items `a` less than `x` | `1 3 5 7 9 bin 8` → `4` |
| `a binl x` | element-wise `bin` (`a bin/x`) | `1 3 5 7 9 binl 5 8 0` → `2 4 0` |
| `a dv x` | drop items of `a` equal to value `x` | `1 2 3 2 4 dv 2` → `1 3 4` |
| `a dvl x` | drop items of `a` equal to any value in list `x` | `1 2 3 4 dvl 2 3` → `1 4` |
| `a di x` | drop items of `a` at index/indices `x` | `1 2 3 4 5 di 1 3` → `1 3 5` |
| `a sv x` | scalar from vector — decode digits `x` in base `a` | `10 sv 1 2 3 4` → `1234` |
| `a vs x` | vector from scalar — encode `x` in base `a` | `10 vs 1234` → `1 2 3 4` |
| `kv x` | list from vector (non-promoted homogeneous list) | `kv 1 2 3` → `(1;2;3)` |
| `vk x` | vector from list | `vk kv 1 2 3` → `1 2 3` |

### Conversion and Serialization

| Builtin | Description | Example |
|---------|-------------|---------|
| `bd x` | bytes from data | |
| `db x` | data from bytes | `db bd 1 2 3` → `1 2 3` |
| `hb x` | hex string from bytes | |
| `bh x` | bytes from hex string | `db bh hb bd 1 2 3` → `1 2 3` |
| `zb x` | compress bytes | |
| `bz x` | decompress bytes | `db bz zb bd 1 2 3` → `1 2 3` |
| `val x` | valence of a function | `val{x+y}` → `2` |
| `4: x` | type code of `x` | `4:1 2 3` → `-1` |
| `5: x` | printable form of `x` | `5:1 2 3` → `"1 2 3"` |
| `jk x` | JSON text from data — see [JSON](#json) | `jk 1 2 3` → `"[1,2,3]"` |
| `kj t` | data from JSON text | `kj "[1,2,3]"` → `1 2 3` |
| `md5 x` | MD5 digest (hex string) | `md5"abc"` → `"900150983cd24fb0d6963f7d28e17f72"` |
| `sha1 x` | SHA-1 digest | |
| `sha2 x` | SHA-256 digest | |
| `(iv;key) encrypt x` | AES-256 encrypt (`iv:16 draw 256`, `key:32 draw 256`) | |
| `(iv;key) decrypt x` | AES-256 decrypt | |

`md5` `sha1` `sha2` `encrypt` `decrypt` accept `x` of type `-3` `4` `-4` `0`.

#### Serializing a function

A lambda serializes as its definition, so its **globals are not carried**: they
resolve against whatever workspace deserializes it. A **closure** also carries
its **captured environment** — the locals of the enclosing functions it closed
over — so it computes the same answer wherever it is reassembled, including on
the far side of an [IPC](#ipc) message.

```
  g:100
  u:{c:x;{c+g+x}}    / c is captured (a local of u); g is a global
  v:u 3
  (db bd v)1         / 104 here.  On a peer with no `g`: a value error.
```

Each `bd` takes a **snapshot**, so a serialized closure that mutates what it
captured starts from the value it was sent with — two processes never share
mutable state through a wire. Nested captures, a captured function and a
captured closure all travel.

<a id="json"></a>
#### JSON

`jk x` **serializes** data `x` to JSON text, a char vector; `kj t` **parses**
JSON text `t` into data. The names read like [`bd`/`db`](#conversion-and-serialization):
JSON from k, k from JSON. A string is just data to `jk`, so `jk "hello"` is
`"\"hello\""`.

| JSON | gk |
|------|----|
| object | dict — every key must be a [name](#dictionaries), `domain` error otherwise |
| array | list; an all-numeric array is a typed vector of its widest member (int < long < float), with `null` as that type's null |
| string | char vector (`\uXXXX` and surrogate pairs decode to UTF-8) |
| number | int if it fits `i32`, long if it fits `i64`, else float; a fraction or exponent is always a float |
| `true` `false` | `1` `0` |
| `null` | `nul` |

```
  j:kj "{\"id\":3000000000,\"tags\":[\"a\",\"b\"],\"v\":[1,2.5,null]}"
  j.id
3000000000j
  j.v
1 2.5 0n
  jk j
"{\"id\":3000000000,\"tags\":[\"a\",\"b\"],\"v\":[1.0,2.5,null]}"
```

Unlike a source literal, where a bare `3000000000` saturates to `0I`, a JSON
integer widens to whatever holds it: JSON carries 64-bit ids and has no `j`.

**Writing.** A dict is an object, a list or vector an array, a char vector a
string, a symbol a string, a char atom a one-character string, `nul` is
`null`. Integers write as digits (a null as `null`). Floats print as
[`5:`](#conversion-and-serialization) does at the current `\p` precision,
always with a point or exponent so they read back as floats; a float null or
infinity, which JSON cannot spell, writes as `null`. Anything else — a
function, a handle — is a `type` error. A round trip loses what JSON cannot
carry: booleans come back as ints, symbols as strings, a long that fits `i32`
as an int, an `f32` as a float.

**Layout.** The text is compact. `\j n` (a [system command](#system-commands),
like `\p`) indents it by `n` spaces per level for reading: one member per
line, a space after the colon, a typed vector still on one line, an empty
object or array still `{}` or `[]`. `\j 0` restores compact text. `jk kj t`
reformats JSON text `t` either way.

```
  \j 2
  `0:,jk .+(`id`tags`v;(3000000000j;`a`b;1 2.5 0n))
{
  "id": 3000000000,
  "tags": ["a","b"],
  "v": [1.0,2.5,null]
}
  \j 0
```

**Errors:** `kj`: `parse` for malformed text, including anything after the
value; `domain` for an object key that is not a name; `type` for an argument
that is not a string. `jk`: `type` for a value with no JSON form. Either way,
`stack` for nesting deeper than 2048 levels.

### Time

Time builtins use an epoch of **2035-01-01** (Julian day `0` is a Monday).

| Builtin | Description | Example |
|---------|-------------|---------|
| `gtime x` | GMT date-time from timestamp → `YYYYMMDD HHMMSS` | `gtime 0` → `20350101 0` |
| `ltime x` | local date-time from timestamp (timezone-dependent) | |
| `lt x` | local timestamp (days since 2035, float) | |
| `tl x` | GMT timestamp from local timestamp (inverse of `lt`) | |
| `jd x` | Julian day number from `YYYYMMDD` | `jd 20231225` → `-4025` |
| `dj x` | `YYYYMMDD` from Julian day number | `dj 0` → `20350101` |
| `sleep x` | sleep `x` milliseconds | |

### Random

| Builtin | Description |
|---------|-------------|
| `a draw x` | `a` random picks from `!x`; `a draw -x` deals without repeats; `a draw 0` draws floats in `(0,1)`; with a list `x`, `a` picks of its items, keeping the list's type (see [`a?x`](#d-find)) |

### I/O

| Builtin | Description |
|---------|-------------|
| `0: x` | read lines from file `x` |
| `a 0: x` | write lines `x` to file `a` (file on the left) |
| `(s;d) 0: x` | read delimited text (CSV) with schema `s` — see [Delimited Records](#delimited-records) |
| `a 0: d` | write a dict of columns `d` to file `a` as CSV |
| `1: x` | read k data from file `x` |
| `a 1: x` | write k data `x` to file `a` |
| `2: x` | read serialized k data from file `x` |
| `f 2: (e;t)` | link object code — see below |
| `6: x` | read bytes from file `x` |
| `a 6: x` | write bytes `x` to file `a`; `(,a) 6: x` appends |

<a id="link-object-code"></a>
#### Link Object Code — `f 2: (e;t)`

Loads a shared object and makes one of its exported C functions callable from
gk. `f` is the path to the shared library (`.so` / `.dylib` / `.dll`), `e` is the
symbol name of the function to expose, and `t` is its number of
parameters, `0–8`. The result is a gk function that can be invoked like any other.

A bare `f` with no path separator (e.g. `"mylib.so"`) is resolved from the
**working directory first** (`./mylib.so`), then falls back to the system library
search — so a `.so` you built sits next to your script just works, while a real
system library (`"libm.so.6"`) still resolves. A path that already carries a
separator (`"./mylib.so"`, `"lib/mylib.so"`, or an absolute path) is used verbatim.

```
  add:"libmath.so" 2:("kadd";2)
  add[3;4]
7 
```

**Writing the C/C++ side.** The function receives and returns `K` (gk's 64-bit
tagged word, by value). Include the public header **`gk.h`**.

```c
#include "gk.h"
GK_FN K kadd(K x, K y) {
  return gk_mki(gk_i(x) + gk_i(y));  /* read two ints, make one */
}
```

Mark each exposed function with `GK_FN`.
`gk_i` `gk_f` `gk_j` `gk_e` `gk_c` `gk_s` read an atom; `gk_iv` `gk_fv` … give a
typed pointer to a vector's elements; `gk_mki` `gk_mkf` … `gk_mkiv` `gk_mkstr`
construct atoms and vectors; `gk_err("msg")` raises an error. A symbol is an
interned name and symbols compare by address, so an element you store through
`gk_sv` must be `gk_intern("name")` (or `gk_s` of a symbol gk gave you), never a
raw C string. Build it as a
shared object:
- Linux: `cc -shared -fPIC f.c -o f.so`
- macOS: `cc -shared -fPIC -undefined dynamic_lookup f.c -o f.so`
- Windows: `cl /LD f.c gk.lib` (link gk's import library)

gk exports the `gk_*` ABI so the library resolves it at load.

Arguments are **borrowed**: do not free them (gk owns them); to retain one past
the call use `gk_ref()`. The library stays mapped for the life of the process.

**Dictionaries.** A shim can also build and read gk dictionaries (symbol-keyed
maps), which unlocks libraries that return *named* data — SQLite result sets,
JSON, config trees:

```c
GK_FN K row(K a) {  /* .+(`id`name;(7;"abe")) */
  K d = gk_dnew();
  gk_dset(d, "id",   gk_mki(7));
  gk_dset(d, "name", gk_mkstr("abe"));
  return d;
}
```

`gk_dnew()` makes an empty dict; `gk_dset(d,key,val)` inserts or updates and
returns null, or an error value to hand back to gk (`type` for a non-dict,
`domain` for a key that is not a [name](#dictionaries));
`gk_dict(keys,vals,n)` is one-call sugar when you already have parallel columns
and returns the same `domain` error for a bad key.
Values nest freely — a value may itself be a dict (build the inner one first and
`gk_dset` it in). To read: `gk_isdict(x)`, `gk_dget(d,key)` (the value, or null if
absent), `gk_dkeys(d)` (the key symbol vector), `gk_dvals(d)` (the value list).
A dict reports `gk_t(x)==GK_LIST`; use `gk_isdict` to tell them apart.

`gk_dset` and `gk_dict` **consume** their values — the reference moves into the
dict, so build a value with `gk_mk*` and hand it straight in (do not reuse or
unref it); `gk_ref()` a borrowed argument first if you mean to store it. Keys are
C strings the dict interns. `gk_dvals` normalizes its result, so a homogeneous
value column comes back as a typed vector (a mixed column stays a general list).

**Lambdas.** A lambda passed to a linked function arrives as a value the shim
cannot call but can read: `gk_isfn(x)` tells a lambda apart (like a dict it
reports `gk_t(x)==GK_LIST`), `gk_fntext(f)` is its source text as a char vector,
and `gk_fnget(f,name)` is the value `name` denotes inside it, resolved the way
the body would see it: the lambda's own frame, then the function it was written
in, out to the globals (a value error if undefined, which the shim returns to
raise it; `gk_iserr(x)` tells an error value apart). So a lambda written inside
a function carries that function's locals, and a shim can compile the body for
another engine with its free variables bound:

```c
GK_FN K cu(K f, K x) {           /* g:{a:..;b:..;cu[{a[x]+b[x]};!n]} */
  K text = gk_fntext(f);         /* "{a[x]+b[x]}" */
  K a = gk_fnget(f, "a");        /* g's local a */
  ...
}
```

`domain error` if `f` can't be loaded or `e` can't be resolved within it (an OS
message may also appear); `type error` if `f`, `e`, or `t` are not as described.

#### Fixed-Width Records

Dyadic `0:` and `1:` with a `(types;widths)` left argument load **fixed-width
records** — `0:` from a text file, `1:` from a binary file. The left argument is a
two-item list `(s;w)`: a character vector `s` naming the type of each field and an
integer vector `w` of the same count giving each field's width. Each line (text)
or packed record (binary) is partitioned into fields; the result is a list of
columns, one per non-skipped field, each of length equal to the number of
records.

A third form takes `(f;b;n)` on the right instead of a bare file `f`, reading only
`n` bytes starting at byte offset `b` — for loading slices of a large file.

**Fixed-width text — `(s;w)0:f`**

| `s` | field | column type |
|-----|-------|-------------|
| `I` | integer | `i32` |
| `J` | integer | `i64` |
| `E` | float | `f32` |
| `F` | float | `f64` |
| `C` | character | char vector |
| `S` | symbol | symbol (whitespace-trimmed) |
| (blank) | skip `w` characters | — |

Each `w` is a width in characters; `+/w` must equal the length of every line (a
`length error` otherwise). Numeric fields are parsed leniently (`0N`/`0I` give the
null/infinity of that type). `J` and `E` are gk extensions to the classic `IFCS`
set.

```
/ a text file of three right-justified columns:
/    1     100      1.5
/    2     200      2.5
("IJE";4 9 9)0:"data.txt"
(1 2
 100 200j
 1.5 2.5e)
```

**Fixed-width binary — `(s;w)1:f`** *(a gk extension; the manual's `1:` is the
K-data load/save below)*

| `s` | on-disk | `w` | column type |
|-----|---------|-----|-------------|
| `c` | char | 1 | char vector |
| `b` | byte / bool | 1 | `i32` |
| `s` | short | 2 | `i32` |
| `i` | int | 4 | `i32` |
| `j` | i64 | 8 | `i64` |
| `e` | f32 | 4 | `f32` |
| `f` | float | 8 | `f64` |
| `C` | char | `w` | char vector of width `w` |
| `S` | char | `w` | symbol (whitespace-trimmed) |
| (blank) | — | `w` | skip `w` bytes |

The fixed-numeric letters (`c b s i j e f`) require the exact `w` shown; the file
is read as packed records of `+/w` bytes. The lowercase letters mirror the
uppercase text letters by width: `i`/`j` = 4-/8-byte integer, `e`/`f` = 4-/8-byte
float (cf. text `I`/`J`/`E`/`F`).

```
/ records of (i32; i64; f32; f64):
("ijef";4 8 4 8)1:"data.bin"
(1 2
 100 200j
 1.5 2.5e
 10.5 20.5)
```

A **single type letter** with no width list loads a whole file (or `(f;b;n)`
slice) as one vector of that type — `c` char, `i` int, `j` i64, `e` f32,
`f` float:

```
"i"1:"ints.bin"               / whole file as an int vector
10 20 30 40 50
"i"1:("ints.bin";4;12)        / 12 bytes from offset 4
20 30 40
"j"1:"longs.bin"
1 2 3000000000j
```

<a id="delimited-records"></a>
#### Delimited Records (CSV)

Dyadic `0:` with a `(types;delimiter)` left argument loads **delimited text**
— CSV and its relatives. `types` is the fixed-width letter string (`I` `J` `E`
`F` `C` `S`, blank skips a field, with the meanings above); the delimiter is a
char: `","` for CSV, `"\t"` for tab-separated, any byte but a quote or a line
break.

```
("ISF";",")0:"data.csv"          / no header: a list of columns
("ISF";,",")0:"data.csv"         / enlisted delimiter: the first record is a header -> dict
("ISF";",")0:("data.csv";b;n)    / a byte slice, as for fixed width
```

A one-letter schema must be enlisted — `(,"I";",")` — because `("I";",")` is
the two-character string `"I,"`, which `0:` takes for a file name to write.

With the header form the result is a dict keyed by the header names (trimmed
of blanks), one column per non-blank letter, so `d.price` is a column. Each
name must be a [name](#dictionaries), `domain` error otherwise: read without
the header and name the columns yourself.

The grammar is RFC 4180: a field that starts with `"` runs to the next lone
`"`, a doubled `""` inside it is a literal quote, and delimiters and line
breaks inside quotes are data. Outside quotes `LF` or `CRLF` ends a record,
empty lines are skipped, and every record must have exactly `#types` fields
(`length` error otherwise). Numeric fields are trimmed and parsed leniently as
for fixed width: an empty field is the column's null, `inf` or `0I` the
infinity. `C` keeps a field's text as is; `S` trims it.

```
/ data.csv:
/   id,name,price
/   1,"Smith, John",1.5
/   2,Jane,
  d:("ISF";,",")0:"data.csv"
  d.name
`"Smith, John" `Jane
  d.price
1.5 0n
```

**Writing — `f 0: d`.** With a dict on the right, `0:` writes it as CSV: a
header of the keys, then one record per row, comma-separated. Every value must
be a vector or list of the same length (`length` error otherwise; an atom
value, or a column item with no text form, is a `type` error). A dict of atoms
is a record, not a table: `.+(!d;,'d[])` makes it the one-row table that
writes as one record. Numbers print as `5:` does at the current `\p`, without
the `j`/`e` type suffixes; a null is an empty field; a float infinity is
`inf`/`-inf`; a string or symbol is quoted when it holds a comma, a quote, or a
line break, with inner quotes doubled. Records end in `LF`. `` ` 0: d `` prints
the same text to the console.

```
  "out.csv" 0: d
  0:"out.csv"
("id,name,price"
 "1,\"Smith, John\",1.5"
 "2,Jane,")
```

**Errors:** `type` for a delimiter that is not a char, a bad letter, or a
non-dict write; `domain` for a quote or line break as the delimiter; `parse`
for a quote that never closes, or a closing quote followed by anything but a
delimiter or line break; `length` for a record with the wrong field count.

### System

| Builtin | Description |
|---------|-------------|
| `exit x` | exit with code |
| `getenv x` | get environment variable |
| `setenv[a;x]` | set environment variable |
| `del x` | delete file `x` |
| `a rename x` | rename file `a` to `x` |

### Matrix

| Builtin | Description |
|---------|-------------|
| `lu x` | LU decomposition `(+P;L;U)` |
| `ldu x` | LDU decomposition `(+P;L;D;U)` |
| `qr x` | QR decomposition `(Q;R)` |
| `svd x` | singular value decomposition `(U;S;+V)`; the matrix is scaled by a power of two first, so entries near `1e300` or `1e-300` decompose; `domain` for a `0n`/`0i` entry, `limit` if the iteration does not converge |
| `inv x` | matrix inverse |
| `det x` | determinant |
| `rref x` | reduced row echelon form |
| `mul[a;x]` | matrix multiply |
| `lsq[a;x]` | least squares solve |

### Reserved Names — `.r`

Every builtin name (`sin`, `draw`, `bd`, `dv`, …, plus `nul` and the
`do` `while` `if` controllers) is **reserved**: assigning to one raises a
`reserved` error.  The full list lives in the read-only namespace **`.r`**,
which sits at the top level beside `.k` and `.z`.  Each reserved name is a
key, and each value is the builtin itself:

```
  !.r                / list every reserved word
`nul `draw `dot `vs `sv `atan2 ...
  .r.sin 0           / the values are the builtins themselves
0.0
  f:.r.dv            / and are first-class values
  f[1 2 3;2]
1 3
  bin:5
reserved error
```

`.r` itself cannot be rebound: `.r:x` and `.r.name:x` are `reserved` errors,
like any single-letter top-level name.

---

## System Commands

| Command | Description |
|---------|-------------|
| `\l file` | load file (searches `GKPATH`, see below) |
| `\t expr` | time expression |
| `\p n` | set print precision (`\p` queries); f64 round-trips at `\p 17`, f32 at `\p 9` |
| `\zc n` | zero-clamp: print near-zero floats as `0.0` (`\zc` queries) |
| `\j n` | indent for [`jk`](#json) text: `n` spaces per level, `0` (the default) compact (`\j` queries) |
| `\e n` | error flag: `1` = suspend into a debug sub-REPL on error (`\e` queries) |
| `\d ns` | change current namespace (`\d` queries) |
| `\m i PORT`, `\m f PORT` | start IPC listener, inline/forking (`\m` queries) — see [IPC](#ipc) |
| `\v` | list variables |
| `\V` | list variables with type/count/refcount and values |
| `\\` | exit |

In the **interactive** top-level REPL, **`\`** alone (then Enter) prints a **help index** of further `\`-topics, for example `\0` (data), `\+` (verbs), `\'` (adverbs), `\_` (reserved), `\.` (assign / control / debug), `\:` (I/O), `\-` (client/server), `` \` `` (OS), `\?` (commands). At nested prompts (e.g. debug under `\e 1`), a lone `\` is **abort**, not this menu.

<a id="command-line"></a>
### Command Line

```
gk [-q] [-i PORT] [-f PORT] [script] [-- args...]
```

`-q` suppresses the banner, `-i`/`-f` start an IPC listener (see [IPC](#ipc)).
The first non-flag token is the script; every later non-flag token is a user
argument, collected as a list of strings in **`.z.i`**. Flags are consumed
wherever they appear, so their position does not matter. `--` ends flag
parsing: everything after it is positional (the script if none has been seen
yet, otherwise a user argument), which is how a script receives an argument
that looks like a flag.

```
$ gk prog.k -q one two        / .z.i is ("one";"two")
$ gk prog.k -- -q --          / .z.i is ("-q";"--")
$ gk -- prog.k one            / prog.k runs; .z.i is ,,"one"
```

**Exit status.** `\\` and end of input exit `0`, and `exit n` exits `n`. Two
cases exit `1`, so that a shell, makefile or CI job can tell a script failed:

- the command-line script could not be opened and input then ends (at a
  terminal gk starts the REPL after reporting it, and that session exits `0`);
- input ends while an error console (the `>` prompt) is still open — a script
  or piped input hit an error and nothing resolved it.

```
$ gk -q job.k </dev/null || echo failed
```

A [trapped](#error-trapping) error opens no console and does not affect the
status; neither does an error you leave with `\` before input ends.

### Load path (`GKPATH`)

`\l` first tries the name as given (so absolute and cwd-relative paths work
unchanged). If that misses **and** the name is not absolute, it searches the
directories in the `GKPATH` environment variable, in order, and loads the
first match. Separator is `:` on unix, `;` on Windows. Files need no `.k`
suffix, so an extension can be loaded by bare name:

```
$ export GKPATH=".:/path/to/scripts
$ ./gk -q
  \l mylib  / loads /path/to/scripts/mylib
```

**Packages.** When the resolved name is a *directory* rather than a file, gk
loads the package entry script `load.k` inside it (the `__init__.py` / `index.js`
convention). So a single `GKPATH` entry can hold many self-contained packages,
each in its own subdirectory. gk ships example packages in `ext/` of the source
tree:

```
ext/
  lin/                / Linux examples
    bignum/
      load.k          / \l bignum loads this
      bignum.so       / the 2:-linked shim (GMP big integers)
    cuda/
      load.k
      cuda.so         / GPU f32 matmul via cuBLAS; exec[f;x]: a scalar lambda as
                      / a CUDA kernel (NVRTC) over a 1D/2D/3D grid, +/ reductions; info[]
  mac/                / macOS examples
    accelerate/
      load.k
      accelerate.dylib  / CPU f32 matmul via the Accelerate BLAS framework
  win/                / Windows examples
    msgbox/
      load.k
      msgbox.dll      / a native Win32 modal dialog (user32 MessageBox)
$ export GKPATH=/path/to/gk/ext/lin    / one entry, many packages
  \l bignum
```

The examples are split by host OS (`lin`/`mac`/`win`) because each shim is
platform-specific -- it links a native library and is built with that
platform's toolchain (a `makefile` on lin/mac, a `make.bat` driving MSVC `cl`
on win). The `2:` ABI itself (`gk.h`) is identical across all three.

The entry script locates its sibling `.so` through **`.z.filepath`** (set by
`\l`/`load` to the path of the script currently being loaded). Since the entry
is always `load.k`, drop that known suffix and append the library name -- a
fixed, absolute path, so a stray `bignum.so` elsewhere on `GKPATH` can never
shadow the right one. A `\d` at the top defines the verbs into a namespace of
the package's name (reached as `bignum.bmul` etc.); `load()` restores the
caller's namespace on return:

```
  \d bignum
  f:((-6)_.z.filepath),"bignum.so"   / drop "load.k", append the lib
  bmul:f 2:("bmul";2)                / -> bignum.bmul
```

(A namespace is just a dict on the ktree, so its name may be anything -- even a
built-in verb. But if it shadows one -- e.g. `\d mul` vs the `mul` primitive --
the bare `mul.gmul` parses as the verb applied to `.gmul`; reach such a
namespace's members by their fully-qualified path, `.k.mul.gmul`.)

This is the intended mechanism for distributable extensions (`2:`-linked
shared-library shims kept outside the core binary): install them anywhere,
point `GKPATH` at the directory, and `\l name` finds the package. Only `\l`
searches `GKPATH`; the command-line script argument (`gk file`) stays literal
(though it, too, loads `load.k` if handed a directory).

---

## IPC

gk has built-in IPC over TCP. A gk process can open a connection to a peer,
send messages synchronously or asynchronously, and act as a server that
receives messages and dispatches them to user-defined handlers.

```
  sync  (h 4:msg)                 async  (h 3:msg)
    client       server             client       server
      | --SYNC--> |                   | --ASYNC-> |
      |           | .m.g msg          |           | .m.s msg
      | <--RSP--- |                   |           | (no reply)
      v           v                   v           v
    result      continue            null        continue
```

### Quick Start

server:
```
  f:{x+y+z}
  \m i 5555            / listen on port 5555, inline
```

client (in another gk):
```
  h:3:("localhost";5555)
  h 4:"2+2"            / sync: -> 4
  h 4:(`f;1 2 3)       / sync: apply server-side f to 1 2 3 -> 6
  h 3:"a::42"          / async: no reply
  3:h                  / close
```

### Client

A connection handle is an `int` returned by `3:(host;port)`. Messages flow in both
directions on one open handle. Handles are persistent until you close
them.

```
h:3:(host;port)    open: host is sym or string
h 3:msg            async: send msg, do not wait for a reply
h 4:msg            sync:  send msg, wait for response
3:h                close handle h
(host;port) 3:msg  async with implicit open (handle is cached, not closed)
(host;port) 4:msg  sync  with implicit open (handle is cached, not closed)
```

`msg` is any K value. It is serialized to gk's binary form and reassembled
on the server.

#### Host forms

All of these open a connection to port 5555 on the local machine:

```
  h:3:("localhost";5555)
  h:3:(`localhost;5555)
  h:3:(`;5555)
  h:3:("127.0.0.1";5555)
```

#### Sync result

`h 4:msg` returns the handler's result value, or raises whatever error
the handler raised. The error surfaces on the client side with its
original message. Errors traverse IPC just like any other k data type.

```
  h 4:"1+`foo"
type error
  h 4:"'\"custom\""
custom
```

To trap remote errors locally:

```
  @[{h 4:x};"1+`foo";:]
(1;"type")
```

A reply that this process cannot deserialize raises the decode error (`parse`,
`type`, ...) from the call in the same way, and the handle stays usable. The
usual cause is a closure sent by a different gk version whose definition this
one does not parse.

#### Async result

`h 3:msg` returns `null` immediately; the call does not wait for the
server handler to run. Server-side errors go through the usual `\e`
path: under `\e 0` they are silently dropped, under `\e 1` the server
drops into a debug sub-REPL (there is no caller to surface them to
either way). Use async for fire-and-forget updates, state mutation,
logging, etc.

#### Implicit open

You can skip the explicit `h:3:(host;port)` step by passing the `(host;port)`
pair directly on the left of `3:` / `4:`:

```
  (`;5555) 4:"2+2"             / -> 4
  (`;5555) 3:(`log;`hello)     / async, no reply
```

The first call opens a connection; subsequent calls to the same
`(host;port)` reuse the same underlying handle. The handle is **not**
closed on return — it stays in gk's conn table until process exit or
until you close it explicitly:

```
  h:3:(`;5555)    / grabs the same handle (dedup)
  3:h             / closes it
```

The return value matches the explicit-handle form: `null` for `3:`,
the remote response (or raised error) for `4:`. Errors from the open
step (e.g. connection refused) are raised just like send errors and can
be trapped with `.[f;x;:]`.

### Server

One gk process can run up to two listeners at the same time: an
inline listener and a forking listener, on different ports.

```
\m i PORT    start inline listener   (PORT 0 stops it)
\m f PORT    start forking listener  (POSIX only; PORT 0 stops it)
\m i         show inline  port (0 if not bound)
\m f         show forking port (0 if not bound)
\m           show both, tagged 'i' / 'f'
```

Equivalent CLI flags at startup:

```
gk -i 5555 -f 5556 [script]
```

> **Warning: a listener is remote code execution by design.** It accepts
> connections on **every** network interface, with no authentication, and the
> default [handlers](#handlers) evaluate whatever a peer sends — including
> `\` system commands and file I/O, with your privileges. Only listen on a
> network where you trust every host that can reach the port (firewall it
> otherwise), or replace `.m.g` and `.m.s` with handlers that accept only
> what you intend to serve.

#### Inline

All accepted connections are serviced by the single gk process.
Handlers run in the REPL's event loop.

#### Forking

Each newly accepted connection is handed off to a child via `fork()`.
The child serves only that one connection, then exits. The parent
resumes accepting. This gives each peer a fresh, isolated copy of the
gk namespace — useful when handlers mutate state that you don't want
bleeding between clients.

forking mode is **POSIX only**. On Windows, `\m f PORT` returns
`fork: not supported on windows`.

#### Rebind semantics

Binding the same slot to the same port is an error:

```
  \m i 5555
  \m i 5555
bind: Address already in use
```

Rebinding to a different port succeeds atomically. If the new bind
fails, the existing listener is left intact.

The two slots are independent; binding forking while inline is already
listening (or vice versa) works, provided the ports differ.

#### Stopping a listener

```
  \m i 0      / stop inline slot
  \m f 0      / stop forking slot
```

Listeners persist across sub-REPLs (`\\` into a nested REPL does not
close them). Stop them explicitly with `\m X 0`, or let process exit do
it. Client handles opened with `3:(host;port)` are similarly persistent;
close with `3:h`.

### Handlers

Three overridable globals control dispatch:

| global | default    | fires on                  | result        |
|--------|------------|---------------------------|---------------|
| `.m.s` | `{. x}`    | `h 3:msg` (async)         | discarded     |
| `.m.g` | `{. x}`    | `h 4:msg` (sync)          | sent back     |
| `.m.c` | `""`       | peer disconnect           | discarded     |

The default handler for `.m.s` and `.m.g` is `{. x}`:

- `. "!10"` — if `x` is a char vector, treat it as K source and evaluate.
- ``. (`g;1 2 3)`` — if `x` is a `(fn;args)` pair, apply the function to the args.

So out of the box, a freshly started gk server handles both raw code
strings and typed function calls:

```
  h 4:"!10"           / -> 0 1 2 3 4 5 6 7 8 9
  h 4:(`g;1 2 3)      / -> g[1;2;3]
```

#### `.m.c` is a string, not a lambda

`.m.c` is executed when a connection is closed.
Anything that isn't a non-empty char vector (including lambdas,
symbols, ints, lists, and the default `""`) is silently ignored.

```
  .m.c:"closed+:1"    / bumps a global each time a peer goes away
```

#### Overriding

Assign a new lambda to wrap or replace the default:

```
  .m.g:{hist,:,x; . x}    / log and execute every sync msg
  .m.s:{`0:x}             / async messages just get printed
```

Handler errors follow the server's `\e` setting. Under `\e 0` a sync
handler error is sent straight back to the client as a raised error;
async handler errors are printed on the server and dropped. Under
`\e 1` the error drops the server into a debug sub-REPL so you can
inspect state — IPC dispatch (and any client blocked on a sync
response) pauses until you exit the sub-REPL with `\`, at which point
a waiting sync client receives `abort` as a raised error. Headless
servers should run `\e 0` so a handler error can never leave a peer
waiting.

#### `.z.w`

Inside `.m.s`, `.m.g`, and `.m.c`, the global `.z.w` holds the handle of
the peer whose message is being dispatched. Outside handler context
it reads as `0`.

```
  .m.s:{`0:"msg from handle ",($.z.w),"\n"}
  .m.c:"`0:\"peer \",($.z.w),\" disconnected\\n\""
```

### Draining a Batch of Asyncs

Messages on a single conn are dispatched strictly in order, so a sync
on the same conn after a burst of asyncs acts as a barrier — its
response can't come back until every prior async has finished
running:

```
  {(`;5555) 3:x}'msgs    / fire a batch, non-blocking
  (`;5555) 4:"0"         / returns once the whole batch has been handled
```

This is usually what you want instead of `sleep`.

---

## Timer

gk has a built-in recurring timer. You set an interval and a function;
the function fires at the top-level REPL prompt every `interval`
seconds until you turn it off.

<a id="timer-quick-start"></a>
### Quick Start

```
  timer(1;{`0:"tick\n"})    / fire every 1s
  ...
  timer(0;{x})              / interval 0 disables
```

<a id="timer-surface"></a>
### Surface

The timer is a single monadic builtin, `timer`. It has two forms:

```
timer (t;f)        SET. t is seconds (int or float, 0 disables);
                   f is a 1-valence fn called as f[nul] each tick,
                   OR a sym `g referring to a global g (resolved at
                   every tick). Returns nul.
timer x            QUERY (anything that isn't a 2-element value:
                   timer[], timer nul, timer`, timer 1, ...).
                   Returns the current (t;f). Before any set,
                   returns (0.0;{}).
```

Examples:

```
  timer[]
(0.0;{})
  timer(0.5;{!10})
  timer[]
(0.5;{!10})
  timer 0                   / 0 by itself is a query, not a set
(0.5;{!10})
  timer(0;{})               / disable
  timer[]
(0.0;{})
```

<a id="timer-set-form-validation"></a>
### Set-form Validation

A 2-element argument is *always* interpreted as a set attempt, even
when k normalizes it to a typed vector (e.g. `(1;5)` is the int
vector `1 5`, not a mixed list). Bad shapes raise an error rather
than silently falling back to the query path:

```
  timer("a";5)              / interval not numeric
type error
  timer(-1;{x})             / interval negative
domain error
  timer(1;5)                / fn not callable
type error
  timer(1;`undefined)       / sym doesn't resolve
value error
  timer(1;{x+y})            / valence != 1
valence error
  timer 1 2                 / same: 2-element int vector
type error
```

Valence is checked strictly: the fn must have valence exactly 1.
`{x+y}` would just project on `nul` rather than fire, which is never
what you want.

<a id="timer-pass-by-reference"></a>
### Pass by Reference (sym)

The fn can be a sym referring to a global function, mirroring
``` `f . ` ``` (apply by reference). The sym is resolved at *every*
tick, so redefinitions are picked up live:

```
  f:{!3}
  timer(0.5;`f)             / fires {!3}
0 1 2
0 1 2
  f:{!7}                    / next tick fires the new f
0 1 2 3 4 5 6
0 1 2 3 4 5 6
  timer[]
(0.5;`f)                    / query returns the sym, not the fn
```

If the sym stops resolving (deleted, rebound to a non-callable, or
rebound to a non-1-valence fn), the corresponding error prints at
the next tick and the timer stays armed -- restoring the global
resumes ticking on the following interval.

<a id="timer-tick-output"></a>
### Tick Output

Tick handler results follow the REPL's echo rules: a non-nul result
is printed via `kprint`, suppressed under `-q`. Return `nul`
explicitly when you want a silent tick:

```
  timer(1;{!5})
0 1 2 3 4
0 1 2 3 4
...

  timer(1;{!5;nul})         / compute, then return nul
  ...                       / no output
```

<a id="timer-semantics"></a>
### Semantics

- **top-level only.** Ticks fire only at the top-level REPL
  prompt. Sub-REPLs (entered via `\` after an error under `\e 1`,
  or any other recursive REPL), script `load()`, and the wait
  inside an IPC sync call (`h 4:msg`) all suppress firing.
- **re-entrancy guard.** A tick is skipped if the previous handler
  hasn't returned yet. Long-running handlers won't stack.
- **missed ticks are dropped.** The next fire is scheduled
  `interval` seconds from when the previous handler *returned*,
  not from when it was supposed to fire. There is no catch-up.
- **cleared on fork.** An IPC fork child inherits no timer
  schedule. The parent's timer continues unaffected.
- **persists across script load.** A script can install a timer
  and return; the timer keeps firing once the REPL is reached.
  Subsequent `load()` calls do not clear it.
- **errors honor `\e`.** Under `\e 0` the error is printed and the
  timer keeps running. Under `\e 1` the handler error drops you
  into a debug sub-REPL, with the timer suspended until you exit
  it with `\`.

<a id="timer-why-builtin"></a>
### Why a Builtin and Not `\t`?

k3 uses `\t expr` for both timing an expression and setting a
recurring timer (the form is overloaded by argument type). gk
splits these: `\t expr` is the one-shot timer, and `timer (t;f)` is
the recurring one. A builtin keeps the recurring form
introspectable (`timer[]` returns the current state) and lets it
participate in normal k expressions, including passing the
`(t;f)` pair around as data.

---

## Watches

A *watch* binds a global variable to an expression that is evaluated
every time that variable is modified.

<a id="watch-quick-start"></a>
### Quick Start

```
  a:b:0
  watch(`a;"b+:1")          / run "b+:1" after each assignment to a
  a:1
  b
1
  a:1
  b
2
```

<a id="watch-surface"></a>
### Surface

Watches are a single monadic builtin, `watch`. It has three forms:

```
watch (`name;"expr")   ARM. Run "expr" after each assignment to the
                       global `name` in the current namespace. Arming
                       an already-watched name replaces its expr.
                       Returns nul.
watch (`name;"")       DISARM. An empty string (or nul) as the expr
                       removes the watch. Returns nul.
                       `name` must be a real variable name; the empty
                       symbol (`) raises `domain`.
watch x                QUERY (anything that isn't a 2-element list:
                       watch[], watch`, watch nul, ...). Returns a list
                       of (`fqname;"expr") pairs, one per armed watch,
                       where fqname is the fully-qualified name. Empty
                       list if none armed.
```

A 2-element list is always the set/clear form, so its first element
must be a symbol -- `watch("a";...)`, `watch(2;...)`, etc. raise
`type`.

Examples:

```
  watch(`a;"b+:1")
  watch(`c;"b+:10")
  watch`
((`.k.a;"b+:1")
 (`.k.c;"b+:10"))
  watch(`a;"")              / disarm a
  watch`
,(`.k.c;"b+:10")
```

<a id="watch-which-assignments"></a>
### Which Assignments Fire

Any assignment that changes the watched variable fires its expr, after
the new value is stored (so the expr observes the post-assignment
state):

```
  a:1                       / plain assign
  a+:1                      / amend (and a*:2, a,:x, ...)
  a::1                      / global-assign from inside a function
  .k.a:1                    / fully-qualified, even from another namespace
  a.x:1                     / a member assign still fires a's watch
  .k.a.x:1                  /   ... qualified, descending through the dict, too
  @[`a;0;:;9]               / amend by reference (.[`a;...] / @[`a;...]),
  @[`.k.a;0;:;9]            /   qualified or not
```

A watch is keyed by **(namespace, name)**. Different k-tree namespaces
(`.k`, `.foo`, ...) can hold same-named variables with independent
watches; a watch fires only for its own namespace's variable:

```
  b:0
  watch(`a;"b+:1")          / watches .k.a
  \d .foo
  y:0
  watch(`a;"y+:100")        / watches .foo.a, independent of .k.a
  \d .k
  a:1                       / fires .k's watch only
  b
1
  .foo.y
0
  .foo.a:1                  / fires .foo's watch only
  .foo.y
100
```

The expr runs in the watched variable's namespace, so a watch armed in
`.foo` resolves the names in its expr against `.foo` regardless of where
the triggering assignment was made.

<a id="watch-reentrancy"></a>
### Re-entrancy

A watch will not re-fire while its own expr is still running, so a watch
whose expr re-assigns its own variable runs once, not forever:

```
  a:0
  watch(`a;"a+:1")
  a:5
  a
6                           / a:5 fired the expr once -> 6, no loop
```

Distinct watches may chain -- if `a`'s expr assigns `b`, then `b`'s
watch fires in turn. A cycle terminates the moment it would re-enter an
already-firing watch.

<a id="watch-errors"></a>
### Errors

An error in a watch expr is reported like any other top-level error and
honors `\e`: under `\e 0` it is returned (and so silently dropped by the
firing assignment); under `\e 1` it prints and drops into a debug
sub-REPL. The triggering assignment itself always completes -- the new
value is stored before the expr runs.

```
  watch(`a;"b+:`")
  a:2
type error
b+:`
 ^
>
```

<a id="watch-semantics"></a>
### Semantics

- **globals only.** Watches apply to global variables. A plain local
  assignment inside a function does not fire a watch (a `::`
  global-assign does).
- **string expr, not a fn.** The expr is gk source evaluated each time
  via the normal parse+eval path, not a stored lambda.
- **introspectable.** `watch[]` returns the armed set as ordinary data
  you can index and inspect.
- **deep assigns fire the enclosing var.** Assigning a member of a
  dictionary variable fires that variable's watch, whether addressed
  relatively (`a.b:1`) or fully-qualified (`.k.a.b:1`) -- the assign
  mutates `a`, so `a`'s watch runs. Each interior path segment is
  checked, so a watch on a sub-namespace var (`.k.a`/`b`) fires too.

---

## Errors

| Error | Cause |
|-------|-------|
| `rank` | wrong number of dimensions |
| `length` | mismatched lengths |
| `type` | wrong type |
| `value` | undefined variable, or string not evaluable |
| `range` | value out of the representable range (e.g. integer overflow `0N div -1`) |
| `domain` | argument outside the verb's valid domain (e.g. `` `zzz$5 ``) |
| `valence` | wrong number of arguments to a function |
| `index` | index out of bounds |
| `int` | non-integer where an integer is required |
| `parse` | syntax error |
| `stack` | recursion too deep |
| `reserved` | assignment to a reserved name (a builtin name — see `!.r` — or a single-letter top-level name, `.k`/`.m` namespace) |
| `wsfull` | workspace full — the requested size is beyond what a vector can hold |

**Running out of memory is fatal.** `wsfull` is an ordinary, trappable error
only when a size is rejected up front (a count past the vector limit, an
unrepresentable shape). When the system actually refuses an allocation, gk
prints `wsfull` and **exits** with status `1` — the session and its workspace
are gone, and an [error trap](#error-trapping) does not catch it. On Linux the
kernel may instead kill the process outright, with no message. Save anything
you cannot recompute before an operation that might not fit.

### Error Trapping
 The result is **`(0;result)`** on success or **`(1;error)`** if `f x` errors.

**`@[f;x;:]`** — trap on **`f @ x`**.

**`.[f;x;:]`** — trap on **`f . x`** (one value: **`,0`**, two: **`(1;2)`**, etc.).

```
  @[{1+`a};0;:]
(1;"type")
  .[{1+`a};,0;:]
(1;"type")
  .[{x+y};(1;`a);:]
(1;"type")
  @[{x+1};5;:]
0 6
```
