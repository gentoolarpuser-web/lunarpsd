#pragma once
#include <linux/types.h>

struct sk_buff {
    struct sk_buff *next;
    struct sk_buff *prev;
    u8 *head;
    u8 *data;
    u8 *tail;
    u8 *end;
    u32 len;
};

struct sk_buff *alloc_skb(unsigned int size, gfp_t priority);
void kfree_skb(struct sk_buff *skb);
void skb_queue_tail(struct sk_buff **queue, struct sk_buff *skb);
struct sk_buff *skb_dequeue(struct sk_buff **queue);

static inline unsigned char *skb_put(struct sk_buff *skb, unsigned int len)
{
    unsigned char *tmp = skb->tail;
    skb->tail += len;
    skb->len += len;
    return tmp;
}

static inline unsigned char *skb_push(struct sk_buff *skb, unsigned int len)
{
    skb->data -= len;
    skb->len += len;
    return skb->data;
}

static inline unsigned char *skb_pull(struct sk_buff *skb, unsigned int len)
{
    skb->len -= len;
    skb->data += len;
    return skb->data;
}

static inline unsigned int skb_headroom(const struct sk_buff *skb)
{
    return (unsigned int)(skb->data - skb->head);
}

static inline void skb_reserve(struct sk_buff *skb, int len)
{
    skb->data += len;
    skb->tail += len;
}
