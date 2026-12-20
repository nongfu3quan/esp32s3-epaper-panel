#pragma once
#include <stdint.h>
#include <string.h>

// 单任务固定容量缓存。桶内仅比较紧凑的键，命中时不用扫描 PSRAM 中的位图。
// 0 是链表哨兵，节点下标从 1 开始，返回给调用方的数组下标从 0 开始。
template<uint16_t Capacity, uint16_t Buckets>
class LruIndex {
  static_assert(Capacity > 0 && Buckets && !(Buckets & (Buckets - 1)), "invalid cache dimensions");
  struct Node {
    uint32_t key;
    uint16_t hashNext, prev, next;
  };
  Node nodes[Capacity + 1];
  uint16_t head[Buckets];
  uint16_t newest, oldest, used;

  static uint16_t bucket(uint32_t key) {
    // Unicode 和字号分布不均，混合高位，避免同字号挤在一个桶中。
    uint32_t h = key * 0x9e3779b1u;
    return (h ^ (h >> 16)) & (Buckets - 1);
  }
  void unlink(uint16_t i) {
    Node& n = nodes[i];
    if (n.prev) nodes[n.prev].next = n.next;
    else newest = n.next;
    if (n.next) nodes[n.next].prev = n.prev;
    else oldest = n.prev;
  }
  void promote(uint16_t i) {
    nodes[i].prev = 0;
    nodes[i].next = newest;
    if (newest) nodes[newest].prev = i;
    else oldest = i;
    newest = i;
  }
public:
  LruIndex() { clear(); }
  void clear() {
    memset(head, 0, sizeof(head));
    newest = oldest = used = 0;
  }
  int find(uint32_t key) {
    for (uint16_t i = head[bucket(key)]; i; i = nodes[i].hashNext) {
      if (nodes[i].key != key) continue;
      if (i != newest) { unlink(i); promote(i); }
      return i - 1;
    }
    return -1;
  }
  // 仅在 find 未命中且数据已经准备好后调用。
  int insertMiss(uint32_t key) {
    uint16_t i;
    if (used < Capacity) i = ++used;
    else {
      i = oldest;
      uint16_t* p = &head[bucket(nodes[i].key)];
      while (*p != i) p = &nodes[*p].hashNext;
      *p = nodes[i].hashNext;
      unlink(i);
    }
    uint16_t& h = head[bucket(key)];
    nodes[i].key = key;
    nodes[i].hashNext = h;
    h = i;
    promote(i);
    return i - 1;
  }
};
