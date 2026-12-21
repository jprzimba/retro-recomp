#include "core/psx/hardware/dma.h"

#include "core/psx/cpu/interrupt.h"
#include "core/psx/hardware/gpu/gpu.h"
#include "core/psx/hardware/io/cdrom_drive.h"
#include "core/psx/hardware/dma_channel.h"
#include "core/psx/hardware/ram.h"
#include "core/psx/hardware/spu/spu.h"
#include "core/psx/hardware/mdec.h"
#include "core/psx/util/log.h"

namespace RetroRecomp::psx::memory {

	constexpr u32 RAM_ADDR_MASK = 0x1FFFFC;

	const DmaChannel &Dma::channel_control(DmaPort port) const {
		const auto port_index = (u32)port;
		Expects(port_index < 7);
		return m_channels[port_index];
	}

	DmaChannel &Dma::channel_control(DmaPort port) {
		const auto port_index = (u32)port;
		Expects(port_index < 7);
		return m_channels[port_index];
	}

	void Dma::reset() {
		m_reg_control = 0x07654321;
		m_reg_interrupt.word = 0;
		m_irq_pending = false;
		m_channels.fill(DmaChannel {});
	}

	void Dma::step() {
		// Request mode (slice) DMAs are paced by the device request lines.
		// MDEC asserts DREQ0 while it wants compressed parameters and DREQ1
		// while decoded data is available for DMA1.
		service_mdec_request(DmaPort::MdecIn, 64);
		service_mdec_request(DmaPort::MdecOut, 64);
		if (m_irq_pending) {
			m_irq_pending = false;
			m_interrupts.trigger(cpu::IrqType::DMA);
		}
	}

	void Dma::do_transfer(DmaPort port) {
		auto &channel = channel_control(port);

		switch (channel.sync_mode()) {
			case DmaChannel::SyncMode::Manual:
				do_block_transfer(port);
				break;
			case DmaChannel::SyncMode::Request:
				if (port == DmaPort::MdecIn || port == DmaPort::MdecOut) {
					service_mdec_request(port, 64);
				} else {
					// GPU/SPU request channels are ready continuously in this
					// baseline, so a burst still completes the whole transfer.
					do_block_transfer(port);
				}
				break;
			case DmaChannel::SyncMode::LinkedList:
				do_linked_list_transfer(port);
				break;
			default:
				LOG_ERROR("Invalid sync mode");
				assert(0);
		}
	}

	void Dma::do_block_transfer(DmaPort port) {
		auto &channel = channel_control(port);

		const s32 addr_step = (channel.memory_address_step() == DmaChannel::MemoryAddressStep::Forward) ? 4 : -4;
		const u32 transfer_word_count = channel.transfer_word_count();

		LOG_DEBUG("Starting DMA block transfer: {} {} RAM, sync mode: {}", dma_port_to_str(port), channel.to_ram() ? "to" : "from", channel.sync_mode_str());

		transfer_words(port, channel.m_base_addr, addr_step, transfer_word_count);
		transfer_finished(channel, port);
	}

	void Dma::transfer_words(DmaPort port, u32 start_addr, s32 addr_step, u32 word_count) {
		auto &channel = channel_control(port);
		address addr = start_addr;

		// TODO: optimize for the few combinations that are actually used

		while (word_count > 0) {
			const auto addr_cur = addr & RAM_ADDR_MASK;

			switch (channel.transfer_direction()) {
				case DmaChannel::TransferDirection::ToRam: {
					u32 src_word {};

					switch (port) {
						case DmaPort::MdecOut:
							src_word = m_mdec.dmaRead();
							break;
						// Not supposed to read from anywhere for OTC, values are specific and depend on the address
						case DmaPort::Otc:
							if (word_count == 1) {
								// Last OTC entry contains the "End of table" marker
								src_word = 0xFFFFFF;
							} else {
								// Each of the rest of the entries points to the previous one
								src_word = (addr - 4) & RAM_ADDR_MASK;
							}
							break;
						case DmaPort::Gpu:
							src_word = m_gpu.dma_read_vram();
							break;
						case DmaPort::Cdrom:
							src_word = m_cdrom.read_word();
							break;
						case DmaPort::Spu:
							src_word = m_spu.dmaRead();
							break;
						default:
							LOG_WARN("DMA transfer to unimplemented port {} requested", static_cast<u8>(port));
					}
					m_ram.write<u32>(addr_cur, src_word);
					m_ram.noteWrite(addr_cur);
					break;
				}
				case DmaChannel::TransferDirection::FromRam: {
					u32 src_word = m_ram.read<u32>(addr_cur);

					switch (port) {
						case DmaPort::MdecIn:
							m_mdec.dmaWrite(src_word);
							break;
						case DmaPort::Gpu:
							// Send packet (which is part of a GP0 command, likely data) to the GPU
							m_gpu.gp0(src_word);
							break;
						case DmaPort::Spu:
							m_spu.dmaWrite(src_word);
							break;
						default:
							LOG_WARN("DMA transfer of word 0x{:08X} to unimplemented port {} requested", src_word, static_cast<u8>(port));
					}
					break;
				}
				default:
					LOG_ERROR("Invalid DMA transfer direction");
					assert(0);
			}
			addr += addr_step;
			word_count -= 1;
		}
	}

	void Dma::service_mdec_request(DmaPort port, u32 max_slices) {
		auto &channel = channel_control(port);
		if (!channel.active() || channel.sync_mode() != DmaChannel::SyncMode::Request) {
			return;
		}

		const s32 addr_step = (channel.memory_address_step() == DmaChannel::MemoryAddressStep::Forward) ? 4 : -4;
		for (u32 slice = 0; slice < max_slices && channel.active(); ++slice) {
			const u32 block_words = channel.request_block_size();
			if (port == DmaPort::MdecIn) {
				if (!m_mdec.dataInRequest()) {
					break;
				}
			} else {
				if (!m_mdec.dataOutRequest() || m_mdec.outputWordCount() < block_words) {
					break;
				}
			}

			transfer_words(port, channel.m_base_addr, addr_step, block_words);
			channel.m_base_addr = (channel.m_base_addr + static_cast<u32>(addr_step) * block_words) & 0x00FFFFFFu;

			u32 remaining = channel.request_block_count();
			if (remaining > 0) {
				--remaining;
			}
			if (remaining == 0) {
				channel.m_block_control.request.block_count = 0;
				transfer_finished(channel, port);
				break;
			}
			channel.m_block_control.request.block_count = static_cast<u16>(remaining);
		}
	}

	void Dma::do_linked_list_transfer(DmaPort port) {
		auto &channel = channel_control(port);

		Expects(channel.transfer_direction() == DmaChannel::TransferDirection::FromRam);
		Expects(port == DmaPort::Gpu);

		address addr = channel.m_base_addr & RAM_ADDR_MASK;

		LOG_DEBUG("Starting DMA linked list transfer: RAM to GPU");

		m_linkedListVisited.reset();
		while (true) { // for each packet in the linked list
			const u32 packetWordAddress = (addr & RAM_ADDR_MASK) >> 2;
			if (m_linkedListVisited.test(packetWordAddress)) {
				// A cyclic list can be produced when a game reuses a packet buffer
				// during a transition (Tekken 3 replay/round-end overlap). Real
				// hardware would spin here; stop after the unique packets instead.
				LOG_WARN("Stopping cyclic DMA linked list at {:08X}", addr);
				break;
			}
			m_linkedListVisited.set(packetWordAddress);
			const u32 packet_header = m_ram.read<u32>(addr);
			auto packet_word_count = packet_header >> 24;

			if (packet_word_count > 0) {
				LOG_DEBUG("GPU packet at {:08X} (words: {})", addr, packet_word_count);
			}

			while (packet_word_count > 0) {
				addr = (addr + 4) & RAM_ADDR_MASK;
				const u32 packet_data = m_ram.read<u32>(addr);

				// Send packet (which is a GP0 command) to the GPU
				m_gpu.gp0(packet_data);

				packet_word_count -= 1;
			}

			// Only check the top bit instead of the whole marker, that's what the hardware does
			if ((packet_header & 0x800000) != 0) {
				break;
			}

			addr = packet_header & RAM_ADDR_MASK;
		}
		transfer_finished(channel, port);
	}

	void Dma::transfer_finished(DmaChannel &channel, DmaPort port) {
		channel.transfer_finished();

		bool is_enabled = m_reg_interrupt.is_port_enabled(port);

		if (is_enabled) {
			m_reg_interrupt.set_port_flags(port, true);
			m_irq_pending = m_reg_interrupt.get_irq_master_flag();
		}
	}

} // namespace memory
