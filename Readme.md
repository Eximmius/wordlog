# wordlog

A dynamically loadable Linux kernel module that:

1. **Provides a userspace interface** via `/proc/wordlog`
   - `write` → stores submitted text in an internal linked list
   - `read`  → returns all stored entries back to userspace
2. **Periodically logs one word per second** using a workqueue + timer

---

### Kernel compatibility

- Requires Linux ≥ 5.6 - proc_ops
- Tested on Linux 6.8.0-117-generic

---

### Compile

```bash
cd wordlog
make
```

Produces `wordlog.ko`.

### Load

```bash
$ sudo insmod wordlog.ko
$ sudo dmesg | grep wordlog | tail -1
[90459.645989] [wordlog] module loaded – /proc/wordlog ready
```

### Write data from userspace

```bash
$ echo "Writing some words to word log..." > /proc/wordlog
$ echo "something else"  > /proc/wordlog
```

### Read data back

```bash
$ cat /proc/wordlog
Writing
some
words
to
word
log...
something
else
```

### Unload

```bash
$ sudo rmmod wordlog
$ sudo dmesg | tail -1
[90669.751399] [wordlog] module unloaded
```

---

## Example Logs

#### Per-word timer output

```bash
$ sudo insmod wordlog.ko
$ echo "one two three four five six seven eight" > /proc/wordlog
$ sudo dmesg -w
[90781.333925] [wordlog] module loaded – /proc/wordlog ready
[90790.805342] [wordlog] stored: "one"
[90790.805346] [wordlog] stored: "two"
[90790.805347] [wordlog] stored: "three"
[90790.805348] [wordlog] stored: "four"
[90790.805349] [wordlog] stored: "five"
[90790.805349] [wordlog] stored: "six"
[90790.805350] [wordlog] stored: "seven"
[90790.805351] [wordlog] stored: "eight"
[90791.565144] [wordlog] word: "one"
[90792.589213] [wordlog] word: "two"
[90793.613289] [wordlog] word: "three"
[90794.637253] [wordlog] word: "four"
[90795.661211] [wordlog] word: "five"
[90796.685110] [wordlog] word: "six"
[90797.709064] [wordlog] word: "seven"
[90798.733046] [wordlog] word: "eight"
$ cat /proc/wordlog
one
two
three
four
five
six
seven
eight
```

#### Ordering

```bash
$ sudo insmod wordlog.ko
$ echo "one two three four five" > /proc/wordlog
$ sleep 3
$ echo "alpha beta gamma" > /proc/wordlog
$ sudo dmesg
[  360.585134] [wordlog] module loaded – /proc/wordlog ready
[  368.311587] [wordlog] stored: "one"
[  368.311589] [wordlog] stored: "two"
[  368.311590] [wordlog] stored: "three"
[  368.311590] [wordlog] stored: "four"
[  368.311591] [wordlog] stored: "five"
[  368.762699] [wordlog] word: "one"
[  369.786455] [wordlog] word: "two"
[  370.810454] [wordlog] word: "three"
[  371.834344] [wordlog] word: "four"
[  372.858496] [wordlog] word: "five"
[  372.912497] [wordlog] stored: "alpha"
[  372.912499] [wordlog] stored: "beta"
[  372.912499] [wordlog] stored: "gamma"
[  373.882481] [wordlog] word: "five"
[  374.906092] [wordlog] word: "alpha"
[  375.930312] [wordlog] word: "beta"
[  376.954298] [wordlog] word: "gamma"
$ cat /proc/wordlog
one
two
three
four
five
alpha
beta
gamma
```
