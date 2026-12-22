/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Command names and field labels in the ICD are literals. Keep their
 * lengths constant so the compiler can emit the stores inline. jb_put
 * handles the first allocation and any later growth, including the NUL. */
static inline __attribute__((always_inline)) void kw_literal(struct jb *b, const char *s, size_t len)
{
    if (b->cap - b->n <= len) {
        jb_put(b, s, len);
        return;
    }
    __builtin_memcpy(b->p + b->n, s, len);
    b->n += len;
    b->p[b->n] = 0;
}

#undef JS
#define JS(b, lit) kw_literal(b, lit, sizeof(lit) - 1)

static inline __attribute__((always_inline)) struct jb *kw_begin_command(VkCommandBuffer c, const char *prefix, size_t len)
{
    struct jb *b = &CB(c)->cmds;
    /* Omit the leading comma on the first command. */
    if (b->n) kw_literal(b, prefix, len);
    else kw_literal(b, prefix + 1, len - 1);
    return b;
}

#define KW_CMD_PREFIX(name) ",{\"c\":\"" name "\""
#define cmd(c, name) kw_begin_command(c, KW_CMD_PREFIX(name), sizeof(KW_CMD_PREFIX(name)) - 1)
