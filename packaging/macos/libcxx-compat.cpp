// SPDX-FileCopyrightText: 2026 Luca Maroglio
// SPDX-License-Identifier: GPL-3.0-only
//
// std::pmr per macOS 13. La libreria C++ di sistema lo contiene solo da macOS 14,
// ma KConfigWidgets e KTextEditor lo usano: senza queste definizioni l'app non si
// avvia su Ventura. Il compilatore non lo segnala (vedi _LIBCPP_AVAILABILITY_HAS_PMR
// in <__configuration/availability.h>).
//
// La libreria riesporta /usr/lib/libc++.1.dylib: chi la usa al posto di quella di
// sistema trova qui std::pmr e tutto il resto là. La collega macos-package.sh, solo
// nel pacchetto Intel. Classi e membri sono quelli di <memory_resource>: la
// disposizione in memoria deve restare la stessa, perché parte del codice è inline.

#include <cstdint>
#include <memory_resource>
#include <new>

_LIBCPP_BEGIN_NAMESPACE_STD
namespace pmr {

namespace {

size_t alignUp(size_t value, size_t align)
{
    return (value + align - 1) & ~(align - 1);
}

class NewDeleteResource final : public memory_resource
{
    void *do_allocate(size_t bytes, size_t align) override
    {
        return ::operator new(bytes, align_val_t(align));
    }
    void do_deallocate(void *p, size_t, size_t align) override
    {
        ::operator delete(p, align_val_t(align));
    }
    bool do_is_equal(const memory_resource &other) const noexcept override
    {
        return &other == this;
    }
};

} // namespace

memory_resource::~memory_resource() = default;

memory_resource *new_delete_resource() noexcept
{
    // Mai distrutta: può servire anche durante la chiusura del programma.
    alignas(NewDeleteResource) static char storage[sizeof(NewDeleteResource)];
    static memory_resource *const resource = ::new (storage) NewDeleteResource;
    return resource;
}

memory_resource *get_default_resource() noexcept
{
    return new_delete_resource();
}

// monotonic_buffer_resource: blocchi sempre più grandi, occupati dalla fine verso
// l'inizio. Il descrittore sta in fondo al blocco, come si aspetta release().
void *monotonic_buffer_resource::do_allocate(size_t bytes, size_t align)
{
    const auto take = [bytes, align](char *start, char *&cur) -> void * {
        if (start == nullptr || size_t(cur - start) < bytes)
            return nullptr;
        const uintptr_t p = (reinterpret_cast<uintptr_t>(cur) - bytes) & ~uintptr_t(align - 1);
        if (p < reinterpret_cast<uintptr_t>(start))
            return nullptr;
        cur = reinterpret_cast<char *>(p);
        return cur;
    };

    if (void *p = take(__initial_.__start_, __initial_.__cur_))
        return p;
    if (__chunks_ != nullptr) {
        if (void *p = take(__chunks_->__start_, __chunks_->__cur_))
            return p;
    }

    const size_t chunkAlign = align > alignof(__chunk_footer) ? align : alignof(__chunk_footer);
    size_t capacity = __default_buffer_capacity;
    if (__chunks_ != nullptr)
        capacity = 2 * (__chunks_->__allocation_size() - sizeof(__chunk_footer));
    else if (__initial_.__start_ != nullptr)
        capacity = 2 * size_t(__initial_.__end_ - __initial_.__start_);
    else if (__initial_.__size_ != 0)
        capacity = __initial_.__size_;
    if (bytes > SIZE_MAX / 4 || align > SIZE_MAX / 4)
        throw bad_alloc();
    capacity = alignUp(capacity > bytes + align ? capacity : bytes + align, alignof(__chunk_footer));

    char *start = static_cast<char *>(__res_->allocate(capacity + sizeof(__chunk_footer), chunkAlign));
    auto *footer = ::new (start + capacity) __chunk_footer;
    footer->__next_ = __chunks_;
    footer->__start_ = start;
    footer->__cur_ = start + capacity;
    footer->__align_ = chunkAlign;
    __chunks_ = footer;
    return take(footer->__start_, footer->__cur_);
}

// unsynchronized_pool_resource: senza pool separati per dimensione. Ogni richiesta
// va alla risorsa a monte e resta in una lista, così release() libera tutto.
struct unsynchronized_pool_resource::__adhoc_pool::__chunk_footer
{
    __chunk_footer *next;
    __chunk_footer *previous;
    void *start;
    size_t size;
    size_t align;
};

void *unsynchronized_pool_resource::__adhoc_pool::__do_allocate(memory_resource *upstream, size_t bytes, size_t align)
{
    if (bytes > SIZE_MAX / 4)
        throw bad_alloc();
    const size_t offset = alignUp(bytes, alignof(__chunk_footer));
    const size_t size = offset + sizeof(__chunk_footer);
    const size_t chunkAlign = align > alignof(__chunk_footer) ? align : alignof(__chunk_footer);
    char *start = static_cast<char *>(upstream->allocate(size, chunkAlign));
    auto *footer = ::new (start + offset) __chunk_footer{__first_, nullptr, start, size, chunkAlign};
    if (__first_ != nullptr)
        __first_->previous = footer;
    __first_ = footer;
    return start;
}

void unsynchronized_pool_resource::__adhoc_pool::__do_deallocate(memory_resource *upstream, void *p, size_t bytes, size_t)
{
    auto *footer = reinterpret_cast<__chunk_footer *>(static_cast<char *>(p) + alignUp(bytes, alignof(__chunk_footer)));
    if (footer->previous != nullptr)
        footer->previous->next = footer->next;
    else
        __first_ = footer->next;
    if (footer->next != nullptr)
        footer->next->previous = footer->previous;
    upstream->deallocate(p, footer->size, footer->align);
}

void unsynchronized_pool_resource::__adhoc_pool::__release_ptr(memory_resource *upstream)
{
    while (__first_ != nullptr) {
        const __chunk_footer footer = *__first_;
        __first_ = footer.next;
        upstream->deallocate(footer.start, footer.size, footer.align);
    }
}

unsynchronized_pool_resource::unsynchronized_pool_resource(const pool_options &options, memory_resource *upstream)
    : __res_(upstream)
    , __fixed_pools_(nullptr)
    , __num_fixed_pools_(0)
    , __options_max_blocks_per_chunk_(uint32_t(options.max_blocks_per_chunk))
{
}

void unsynchronized_pool_resource::release()
{
    __adhoc_pool_.__release_ptr(__res_);
}

void *unsynchronized_pool_resource::do_allocate(size_t bytes, size_t align)
{
    return __adhoc_pool_.__do_allocate(__res_, bytes, align);
}

void unsynchronized_pool_resource::do_deallocate(void *p, size_t bytes, size_t align)
{
    __adhoc_pool_.__do_deallocate(__res_, p, bytes, align);
}

} // namespace pmr
_LIBCPP_END_NAMESPACE_STD
