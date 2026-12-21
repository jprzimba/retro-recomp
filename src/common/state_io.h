#pragma once
// Minimal binary serializer used by Mega Drive save states. The format is
// little-endian host-native (Windows x64) and only read back by the same
// core; every read is bounds-checked so a truncated/corrupt file is rejected
// instead of overrunning the buffer.
#include "common/types.h"
#include <array>
#include <cstring>
#include <type_traits>
#include <vector>

namespace RetroRecomp {

	class StateWriter {
	public:
		explicit StateWriter(std::vector<u8> &out) :
			out_(out) { }

		template <typename T>
		void pod(const T &value) {
			static_assert(std::is_trivially_copyable_v<T>, "save-state pod must be trivially copyable");
			const u8* p = reinterpret_cast<const u8*>(&value);
			out_.insert(out_.end(), p, p + sizeof(T));
		}

		void raw(const void* data, size_t size) {
			if (size == 0) {
				return;
			}
			const u8* p = static_cast<const u8*>(data);
			out_.insert(out_.end(), p, p + size);
		}

		template <typename T, size_t N>
		void fixed(const std::array<T, N> &value) {
			raw(value.data(), sizeof(T) * N);
		}

	private:
		std::vector<u8> &out_;
	};

	class StateReader {
	public:
		StateReader(const u8* data, size_t size) :
			data_(data), size_(size) { }

		template <typename T>
		T pod() {
			static_assert(std::is_trivially_copyable_v<T>, "save-state pod must be trivially copyable");
			if (!ok_ || pos_ + sizeof(T) > size_) {
				ok_ = false;
				return T {};
			}
			T value {};
			std::memcpy(&value, data_ + pos_, sizeof(T));
			pos_ += sizeof(T);
			return value;
		}

		bool raw(void* dst, size_t size) {
			if (size == 0) {
				return ok_;
			}
			if (!ok_ || pos_ + size > size_) {
				ok_ = false;
				return false;
			}
			std::memcpy(dst, data_ + pos_, size);
			pos_ += size;
			return true;
		}

		template <typename T, size_t N>
		bool fixed(std::array<T, N> &value) {
			return raw(value.data(), sizeof(T) * N);
		}

		bool ok() const {
			return ok_;
		}
		size_t remaining() const {
			return ok_ && pos_ <= size_ ? (size_ - pos_) : 0;
		}

	private:
		const u8* data_ = nullptr;
		size_t size_ = 0;
		size_t pos_ = 0;
		bool ok_ = true;
	};

} // namespace RetroRecomp
