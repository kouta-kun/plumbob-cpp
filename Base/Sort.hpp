#pragma once

#include <bit>
#include <cstddef>
#include <span>
#include <utility>

// List<T>.Sort(Comparison<T>) / Array.Sort(array, Comparison<T>): .NET's introspective sort, step for step, so that
// elements the comparison treats as equal end up in the same order. (`std::stable_sort` is for OrderBy.)
namespace Base {

namespace SortDetail {

template <typename T, typename Compare>
void SwapIfGreater(std::span<T> keys, Compare& compare, std::size_t i, std::size_t j) {
    if (i != j && compare(keys[i], keys[j]) > 0) std::swap(keys[i], keys[j]);
}

template <typename T, typename Compare>
void InsertionSort(std::span<T> keys, Compare& compare) {
    for (std::size_t i = 0; i + 1 < keys.size(); i++) {
        T t = std::move(keys[i + 1]);
        std::ptrdiff_t j = static_cast<std::ptrdiff_t>(i);
        while (j >= 0 && compare(t, keys[static_cast<std::size_t>(j)]) < 0) {
            keys[static_cast<std::size_t>(j) + 1] = std::move(keys[static_cast<std::size_t>(j)]);
            j--;
        }
        keys[static_cast<std::size_t>(j + 1)] = std::move(t);
    }
}

template <typename T, typename Compare>
void DownHeap(std::span<T> keys, std::size_t i, std::size_t n, Compare& compare) {
    T d = std::move(keys[i - 1]);
    while (i <= n >> 1) {
        std::size_t child = 2 * i;
        if (child < n && compare(keys[child - 1], keys[child]) < 0) child++;
        if (!(compare(d, keys[child - 1]) < 0)) break;
        keys[i - 1] = std::move(keys[child - 1]);
        i = child;
    }
    keys[i - 1] = std::move(d);
}

template <typename T, typename Compare>
void HeapSort(std::span<T> keys, Compare& compare) {
    const std::size_t n = keys.size();
    for (std::size_t i = n >> 1; i >= 1; i--) DownHeap(keys, i, n, compare);
    for (std::size_t i = n; i > 1; i--) {
        std::swap(keys[0], keys[i - 1]);
        DownHeap(keys, 1, i - 1, compare);
    }
}

template <typename T, typename Compare>
std::size_t PickPivotAndPartition(std::span<T> keys, Compare& compare) {
    const std::size_t hi = keys.size() - 1;
    const std::size_t middle = hi >> 1;
    SwapIfGreater(keys, compare, 0, middle);
    SwapIfGreater(keys, compare, 0, hi);
    SwapIfGreater(keys, compare, middle, hi);
    T pivot = keys[middle];
    std::swap(keys[middle], keys[hi - 1]);
    std::size_t left = 0;
    std::size_t right = hi - 1;
    while (left < right) {
        while (compare(keys[++left], pivot) < 0) {}
        while (compare(pivot, keys[--right]) < 0) {}
        if (left >= right) break;
        std::swap(keys[left], keys[right]);
    }
    if (left != hi - 1) std::swap(keys[left], keys[hi - 1]);
    return left;
}

template <typename T, typename Compare>
void IntroSort(std::span<T> keys, int depthLimit, Compare& compare) {
    std::size_t partitionSize = keys.size();
    while (partitionSize > 1) {
        if (partitionSize <= 16) {
            if (partitionSize == 2) {
                SwapIfGreater(keys, compare, 0, 1);
                return;
            }
            if (partitionSize == 3) {
                SwapIfGreater(keys, compare, 0, 1);
                SwapIfGreater(keys, compare, 0, 2);
                SwapIfGreater(keys, compare, 1, 2);
                return;
            }
            InsertionSort(keys.subspan(0, partitionSize), compare);
            return;
        }
        if (depthLimit == 0) {
            HeapSort(keys.subspan(0, partitionSize), compare);
            return;
        }
        depthLimit--;
        const std::size_t p = PickPivotAndPartition(keys.subspan(0, partitionSize), compare);
        IntroSort(keys.subspan(p + 1, partitionSize - (p + 1)), depthLimit, compare);
        partitionSize = p;
    }
}

}  // namespace SortDetail

// `compare(a, b)` returns a negative, zero or positive int like Comparison<T>.
template <typename T, typename Compare>
void DotNetSort(std::span<T> keys, Compare compare) {
    if (keys.size() > 1) SortDetail::IntroSort(keys, 2 * (static_cast<int>(std::bit_width(keys.size())) - 1 + 1), compare);
}

}  // namespace Base
