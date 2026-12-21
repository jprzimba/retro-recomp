#include "core/psx/hardware/gpu/rasterizer.h"

#include "core/psx/hardware/gpu/gpu.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <numeric>
#include <string>

namespace RetroRecomp::psx::renderer {
	namespace rasterizer {

		PixelRenderType tex_page_col_to_render_type(u8 tex_page_colors);

		template <PixelRenderType RenderType>
		void Rasterizer::draw_pixel(Position pos, const Color3* col, const TextureInfo* tex_info, BarycentricCoords bar, s32 area, DrawCommand::Flags draw_flags) const {
			// Texture stuff, unused for SHADED render type
			TexelPos texel {};

			constexpr bool is_textured = RenderType != PixelRenderType::SHADED;

			if (is_textured) {
				texel = calculate_texel_pos(bar, area, tex_info->uv_active);
			}

			gpu::RGB16 out_color;

			switch (RenderType) {
				case PixelRenderType::SHADED: {
					out_color = calculate_pixel_shaded(*col, bar);
					break;
				}
				case PixelRenderType::TEXTURED_PALETTED_4BIT:
					out_color = calculate_pixel_tex_4bit(*tex_info, texel);
					break;
				case PixelRenderType::TEXTURED_PALETTED_8BIT:
					out_color = calculate_pixel_tex_8bit(*tex_info, texel);
					break;
				case PixelRenderType::TEXTURED_16BIT:
					out_color = calculate_pixel_tex_16bit(*tex_info, texel);
					break;
				default:
					assert(0);
			}

			// Texture color 0x0000 is the transparent texel (raw textures keep
			// their own color; untextured primitives never hit this path).
			if (is_textured && out_color.word == 0x0000) {
				return;
			}

			const auto is_raw = draw_flags.texture_mode == DrawCommand::TextureMode::Raw;

			// Apply texture color or shading (flat/variable texture modulation).
			if (is_textured && !is_raw) {
				float br = 1.0f, bg = 1.0f, bb = 1.0f;
				if (draw_flags.shading == DrawCommand::Shading::Flat) {
					const auto c = gpu::RGB32::from_word(tex_info->color.word());
					br = c.r / 255.0f;
					bg = c.g / 255.0f;
					bb = c.b / 255.0f;
				} else if (draw_flags.shading == DrawCommand::Shading::Gouraud) {
					const auto c = *col;
					const float denom = 255.0f * static_cast<float>(area);
					br = static_cast<float>(bar.a * c[0].r + bar.b * c[1].r + bar.c * c[2].r) / denom;
					bg = static_cast<float>(bar.a * c[0].g + bar.b * c[1].g + bar.c * c[2].g) / denom;
					bb = static_cast<float>(bar.a * c[0].b + bar.b * c[1].b + bar.c * c[2].b) / denom;
				}
				const int nr = std::min(31, static_cast<int>(out_color.r * br * 2.0f + 0.5f));
				const int ng = std::min(31, static_cast<int>(out_color.g * bg * 2.0f + 0.5f));
				const int nb = std::min(31, static_cast<int>(out_color.b * bb * 2.0f + 0.5f));
				out_color.r = static_cast<u16>(nr);
				out_color.g = static_cast<u16>(ng);
				out_color.b = static_cast<u16>(nb);
				out_color.word = static_cast<u16>((out_color.word & 0x8000) | nr | (ng << 5) | (nb << 10));
			}

			// Mask-bit protection: when "preserve masked pixels" is enabled,
			// pixels whose destination mask bit is set must not be modified.
			if (m_gpu.status().preserve_masked_bits && (m_gpu.get_vram_pos(static_cast<u16>(pos.x), static_cast<u16>(pos.y)) & 0x8000u) != 0) {
				return;
			}

			// PSX semi-transparency: ABE must be set on the primitive and, for
			// textured pixels, the texel mask bit (bit 15) must be set. The
			// blend mode comes from GP0(E1) bits 5-6.
			const bool blend = draw_flags.semi_transparency && (!is_textured || (out_color.word & 0x8000u) != 0);
			if (blend) {
				const u16 dst_word = m_gpu.get_vram_pos(static_cast<u16>(pos.x), static_cast<u16>(pos.y));
				const gpu::RGB16 dstColor = gpu::RGB16::from_word(dst_word);
				// Textured polygons carry their own ABR field in the texture-page
				// attribute (bits 5-6), matching GP0(E1). Rectangles use E1 directly.
				const u32 mode = is_textured ? ((tex_info->page >> 5) & 3u) : m_gpu.semiTransparencyMode();
				int r = 0, g = 0, b = 0;
				const int sr = out_color.r, sg = out_color.g, sb = out_color.b;
				const int dr = dstColor.r, dg = dstColor.g, db = dstColor.b;
				switch (mode) {
					case 0: // 0.5 * back + 0.5 * front
						r = (dr + sr) / 2;
						g = (dg + sg) / 2;
						b = (db + sb) / 2;
						break;
					case 1: // back + front
						r = dr + sr;
						g = dg + sg;
						b = db + sb;
						break;
					case 2: // back - front
						r = dr - sr;
						g = dg - sg;
						b = db - sb;
						break;
					default: // back + 0.25 * front
						r = dr + sr / 4;
						g = dg + sg / 4;
						b = db + sb / 4;
						break;
				}
				r = std::clamp(r, 0, 31);
				g = std::clamp(g, 0, 31);
				b = std::clamp(b, 0, 31);
				out_color.r = static_cast<u16>(r);
				out_color.g = static_cast<u16>(g);
				out_color.b = static_cast<u16>(b);
				out_color.word = static_cast<u16>((out_color.word & 0x8000u) | r | (g << 5) | (b << 10));
			}

			// GP0(E6).0 forces the mask bit on every drawn pixel; otherwise the
			// primitive/texel mask bit is carried through.
			if (m_gpu.status().force_set_mask_bit) {
				out_color.word = static_cast<u16>(out_color.word | 0x8000u);
			}
			m_gpu.set_vram_pos<false>(pos.x, pos.y, out_color.word);
		}

		gpu::RGB16 Rasterizer::calculate_pixel_shaded(Color3 colors, BarycentricCoords bar) {
			// https://codeplea.com/triangular-interpolation

			const auto w = (float)(bar.a + bar.b + bar.c);
			const u8 r = (u8)((colors[0].r * bar.a + colors[1].r * bar.b + colors[2].r * bar.c) / w);
			const u8 g = (u8)((colors[0].g * bar.a + colors[1].g * bar.b + colors[2].g * bar.c) / w);
			const u8 b = (u8)((colors[0].b * bar.a + colors[1].b * bar.b + colors[2].b * bar.c) / w);

			return gpu::RGB16::from_RGB(r, g, b);
		}

		gpu::RGB16 Rasterizer::calculate_pixel_tex_4bit(TextureInfo tex_info, TexelPos texel_pos) const {
			const auto texpage = gpu::Gp0DrawMode { tex_info.page };

			const auto index_x = texel_pos.x / 4 + texpage.tex_base_x();
			const auto index_y = texel_pos.y + texpage.tex_base_y();

			const u16 index = m_gpu.get_vram_pos(static_cast<u16>(index_x), static_cast<u16>(index_y));

			const auto index_shift = (texel_pos.x & 0b11) * 4;
			const u16 entry = (index >> index_shift) & 0xF;

			const auto clut_x = tex_info.palette.x() + entry;
			const auto clut_y = tex_info.palette.y();

			const u16 color = m_gpu.get_vram_pos(static_cast<u16>(clut_x), static_cast<u16>(clut_y));

			return gpu::RGB16::from_word(color);
		}

		gpu::RGB16 Rasterizer::calculate_pixel_tex_8bit(TextureInfo tex_info, TexelPos texel_pos) const {
			const auto texpage = gpu::Gp0DrawMode { tex_info.page };

			const auto index_x = texel_pos.x / 2 + texpage.tex_base_x();
			const auto index_y = texel_pos.y + texpage.tex_base_y();

			const u16 index = m_gpu.get_vram_pos(static_cast<u16>(index_x), static_cast<u16>(index_y));

			const auto index_shift = (texel_pos.x & 0b01) * 8;
			const u16 entry = (index >> index_shift) & 0xFF;

			const auto clut_x = tex_info.palette.x() + entry;
			const auto clut_y = tex_info.palette.y();

			const u16 color = m_gpu.get_vram_pos(static_cast<u16>(clut_x), static_cast<u16>(clut_y));

			return gpu::RGB16::from_word(color);
		}

		gpu::RGB16 Rasterizer::calculate_pixel_tex_16bit(TextureInfo tex_info, TexelPos texel_pos) const {
			const auto texpage = gpu::Gp0DrawMode { tex_info.page };

			const auto color_x = texel_pos.x + texpage.tex_base_x();
			const auto color_y = texel_pos.y + texpage.tex_base_y();

			u16 color = m_gpu.get_vram_pos(static_cast<u16>(color_x), static_cast<u16>(color_y));

			return gpu::RGB16::from_word(color);
		}

		TexelPos Rasterizer::calculate_texel_pos(BarycentricCoords bar, s32 area, Texcoord3 uv) const {
			TexelPos texel;

			// Signed interpolation, then wrap to the 256x256 texture page with a
			// bit mask so negative coordinates cannot index outside VRAM.
			texel.x = static_cast<s32>(std::floor(
				static_cast<float>(bar.a * uv[0].x + bar.b * uv[1].x + bar.c * uv[2].x) / static_cast<float>(area)
			));
			texel.y = static_cast<s32>(std::floor(
				static_cast<float>(bar.a * uv[0].y + bar.b * uv[1].y + bar.c * uv[2].y) / static_cast<float>(area)
			));

			// Texture repeats
			texel.x &= 0xFF;
			texel.y &= 0xFF;

			// Texture mask
			const auto tex_win = m_gpu.m_tex_window;
			texel.x = (texel.x & ~(tex_win.tex_window_mask_x * 8)) | ((tex_win.tex_window_off_x & tex_win.tex_window_mask_x) * 8);
			texel.y = (texel.y & ~(tex_win.tex_window_mask_y * 8)) | ((tex_win.tex_window_off_y & tex_win.tex_window_mask_y) * 8);

			return texel;
		}

		template <PixelRenderType RenderType>
		void Rasterizer::draw_triangle(Position3 pos, const Color3* col, const TextureInfo* tex_info, DrawCommand::Flags draw_flags) {
			// Algorithm from https://fgiesen.wordpress.com/2013/02/08/triangle-rasterization-in-practice/
			// TODO: optimize

			// Determine orientation of 3 points in 2D space
			auto orient_2d = [](Position a, Position b, Position c) -> s32 {
				return ((s32)b.x - a.x) * ((s32)c.y - a.y) - ((s32)b.y - a.y) * ((s32)c.x - a.x);
			};

			// Apply drawing offset
			const auto drawing_offset = m_gpu.m_drawing_offset;

			for (auto i = 0; i < 3; ++i) {
				pos[i].x = static_cast<s16>(pos[i].x + drawing_offset.x);
				pos[i].y = static_cast<s16>(pos[i].y + drawing_offset.y);
			}

			// Short-hands
			const auto v0 = pos[0];
			auto v1 = pos[1];
			auto v2 = pos[2];

			// If CCW order, swap vertices (and tex coords) to make it CW
			const auto area = orient_2d(v0, v1, v2);
			if (area == 0) { // TODO: Is this needed?
				return;
			}
			const auto is_ccw = area < 0;

			if (is_ccw) {
				std::swap(v1, v2);
			}

			// Compute triangle bounding box and clip against drawing area bounds
			const auto da_left = m_gpu.m_drawing_area_top_left.x;
			const auto da_top = m_gpu.m_drawing_area_top_left.y;
			const auto da_right = m_gpu.m_drawing_area_bottom_right.x;
			const auto da_bottom = m_gpu.m_drawing_area_bottom_right.y;
			const s16 min_x = std::max((s16)da_left, std::max((s16)0, std::min({ v0.x, v1.x, v2.x })));
			const s16 min_y = std::max((s16)da_top, std::max((s16)0, std::min({ v0.y, v1.y, v2.y })));
			const s16 max_x = std::min((s16)da_right, std::min((s16)gpu::VRAM_WIDTH, std::max({ v0.x, v1.x, v2.x })));
			const s16 max_y = std::min((s16)da_bottom, std::min((s16)gpu::VRAM_HEIGHT, std::max({ v0.y, v1.y, v2.y })));

			// Rasterize
			Position p_iter;
			for (p_iter.y = min_y; p_iter.y < max_y; p_iter.y++) {
				for (p_iter.x = min_x; p_iter.x < max_x; p_iter.x++) {
					// Determine barycentric coordinates
					const auto w0 = orient_2d(v1, v2, p_iter);
					auto w1 = orient_2d(v2, v0, p_iter);
					auto w2 = orient_2d(v0, v1, p_iter);

					// If p is on or inside all edges, render pixel
					if (w0 >= 0 && w1 >= 0 && w2 >= 0) {
						if (is_ccw) {
							std::swap(w1, w2);
						}
						const auto area_abs = std::abs(area);
						const auto bar = BarycentricCoords { w0, w1, w2 };
						draw_pixel<RenderType>(p_iter, col, tex_info, bar, area_abs, draw_flags);
					}
				}
			}
		}

		void Rasterizer::draw_triangle_textured(Position3 tri_positions, const Color3* col, TextureInfo tex_info, DrawCommand::Flags draw_flags, PixelRenderType pixel_render_type) {
			switch (pixel_render_type) {
				case PixelRenderType::TEXTURED_PALETTED_4BIT:
					draw_triangle<PixelRenderType::TEXTURED_PALETTED_4BIT>(tri_positions, col, &tex_info, draw_flags);
					break;
				case PixelRenderType::TEXTURED_PALETTED_8BIT:
					draw_triangle<PixelRenderType::TEXTURED_PALETTED_8BIT>(tri_positions, col, &tex_info, draw_flags);
					break;
				case PixelRenderType::TEXTURED_16BIT:
					draw_triangle<PixelRenderType::TEXTURED_16BIT>(tri_positions, col, &tex_info, draw_flags);
					break;
				case PixelRenderType::SHADED:
				default:
					LOG_ERROR("Invalid textured PixelRenderType");
					break;
			}
		}

		void Rasterizer::draw_polygon_impl(Position4 positions, Color4 colors, TextureInfo tex_info, bool is_quad, DrawCommand::Flags draw_flags) {
			// Consolidate args data and call appropriate drawing functions
			const auto end_tri_idx = is_quad ? QuadTriangleIndex::Second : QuadTriangleIndex::First;
			const auto is_textured = draw_flags.texture_mapped;

			const auto texpage = gpu::Gp0DrawMode { tex_info.page };
			auto pixel_render_type = tex_page_col_to_render_type(texpage.tex_page_colors);

			const Position3 tri_positions_first = { positions[0], positions[1], positions[2] };
			const Color3 tri_colors_first = { colors[0], colors[1], colors[2] };

			const Position3 tri_positions_second = { positions[1], positions[2], positions[3] };
			const Color3 tri_colors_second = { colors[1], colors[2], colors[3] };

			Position3 tri_positions = tri_positions_first;
			Color3 tri_colors = tri_colors_first;

			QuadTriangleIndex tri_idx = QuadTriangleIndex::First;
			while (tri_idx <= end_tri_idx) {
				if (is_textured) { // Textured
					if (tri_idx == QuadTriangleIndex::Second) { // rendering second triangle
						tri_positions = tri_positions_second;
						tri_colors = tri_colors_second;
					}
					tex_info.update_active_triangle(tri_idx);

					draw_triangle_textured(tri_positions, &tri_colors, tex_info, draw_flags, pixel_render_type);
				} else { // Non-textured
					if (tri_idx == QuadTriangleIndex::Second) { // rendering second triangle
						tri_positions = tri_positions_second;
						tri_colors = tri_colors_second;
					}
					draw_triangle<PixelRenderType::SHADED>(tri_positions, &tri_colors, nullptr, draw_flags);
				}

				tri_idx = (QuadTriangleIndex)((u32)tri_idx + 1);
			}
		}

		void Rasterizer::extract_draw_data_polygon(const DrawCommand::Polygon &polygon, const std::vector<u32> &gp0_cmd, Position4 &positions, Color4 &colors, TextureInfo &tex_info) const {
			const auto vertex_count = polygon.get_vertex_count();
			u8 arg_idx = 1;

			// Gather data from command words
			for (auto v_idx = 0; v_idx < vertex_count; ++v_idx) {
				positions[v_idx] = Position::from_gp0(gp0_cmd[arg_idx++]);

				// Vertex color words are present for raw textures too, and for
				// untextured primitives the raw-texture flag has no meaning.
				if (polygon.shading == DrawCommand::Shading::Flat || v_idx == 0) {
					colors[v_idx] = Color::from_gp0(gp0_cmd[0]);
				}
				if (polygon.texture_mapping) {
					if (v_idx == 0) {
						tex_info.palette = Palette::from_gp0(gp0_cmd[arg_idx]);
					}
					if (v_idx == 1) {
						tex_info.page = (gp0_cmd[arg_idx] >> 16) & 0xFFFF;
					}
					tex_info.uv[v_idx] = Texcoord::from_gp0(gp0_cmd[arg_idx++]);
				}
				if (polygon.shading == DrawCommand::Shading::Gouraud && v_idx < vertex_count - 1) {
					colors[v_idx + 1] = Color::from_gp0(gp0_cmd[arg_idx++]);
				}
			}
			tex_info.color = colors[0];

			// TODO: semi transparency
			// TODO: raw textures
			// TODO: dithering
		}

		void Rasterizer::draw_polygon(const DrawCommand::Polygon &polygon) {
			const auto gp0_cmd = m_gpu.gp0_cmd();

			Position4 positions {};
			Color4 colors {};
			TextureInfo tex_info {};

			extract_draw_data_polygon(polygon, gp0_cmd, positions, colors, tex_info);

			draw_polygon_impl(positions, colors, tex_info, polygon.is_quad(), *(DrawCommand::Flags*)&polygon);
		}

		void Rasterizer::extract_draw_data_rectangle(const DrawCommand::Rectangle &rectangle, const std::vector<u32> &gp0_cmd, Position4 &positions, Color4 &colors, TextureInfo &tex_info, Size &size) const {
			const auto is_textured = rectangle.texture_mapping;

			u8 arg_idx = 1;

			// Gather data from command words
			colors[0] = colors[1] = colors[2] = colors[3] = Color::from_gp0(gp0_cmd[0]);
			positions[0] = Position::from_gp0(gp0_cmd[arg_idx++]);

			if (is_textured) {
				tex_info.palette = Palette::from_gp0(gp0_cmd[arg_idx]);
				tex_info.page = (u16)m_gpu.m_draw_mode.word;
				tex_info.color = colors[0];
				tex_info.uv[0] = Texcoord::from_gp0(gp0_cmd[arg_idx++]);
			}
			if (rectangle.is_variable_sized()) {
				size = Size::from_gp0(gp0_cmd[arg_idx++]);
			} else {
				size = rectangle.get_static_size();
			}

			positions[1] = positions[0] + Position { size.width, (s16)0 };
			positions[2] = positions[0] + Position { (s16)0, size.height };
			positions[3] = positions[0] + Position { size.width, size.height };

			if (is_textured) {
				auto &uv = tex_info.uv;
				uv[1] = uv[0] + Texcoord { size.width, (s16)0 };
				uv[2] = uv[0] + Texcoord { (s16)0, size.height };
				uv[3] = uv[0] + Texcoord { size.width, size.height };
			}
		}

		void Rasterizer::draw_rectangle(const DrawCommand::Rectangle &rectangle) {
			Position4 positions {};
			Color4 colors {};
			TextureInfo tex_info {};
			Size size {};

			extract_draw_data_rectangle(rectangle, m_gpu.gp0_cmd(), positions, colors, tex_info, size);
			// TODO: semi transparency
			// TODO: raw textures
			const auto is_quad = true;
			draw_polygon_impl(positions, colors, tex_info, is_quad, *(DrawCommand::Flags*)&rectangle);
		}

		void Rasterizer::draw_line_segment(Position start, Position end, Color start_color, Color end_color, DrawCommand::Flags draw_flags) {
			const auto drawing_offset = m_gpu.m_drawing_offset;
			const s32 x0 = static_cast<s32>(start.x) + static_cast<s32>(drawing_offset.x);
			const s32 y0 = static_cast<s32>(start.y) + static_cast<s32>(drawing_offset.y);
			const s32 x1 = static_cast<s32>(end.x) + static_cast<s32>(drawing_offset.x);
			const s32 y1 = static_cast<s32>(end.y) + static_cast<s32>(drawing_offset.y);

			// Lines clip against the inclusive drawing area and VRAM bounds.
			const s32 clip_left = std::max<s32>(0, m_gpu.m_drawing_area_top_left.x);
			const s32 clip_top = std::max<s32>(0, m_gpu.m_drawing_area_top_left.y);
			const s32 clip_right = std::min<s32>(static_cast<s32>(gpu::VRAM_WIDTH) - 1, m_gpu.m_drawing_area_bottom_right.x);
			const s32 clip_bottom = std::min<s32>(static_cast<s32>(gpu::VRAM_HEIGHT) - 1, m_gpu.m_drawing_area_bottom_right.y);
			if (clip_left > clip_right || clip_top > clip_bottom) {
				return;
			}

			const s32 dx = x1 - x0;
			const s32 dy = y1 - y0;
			const s32 adx = std::abs(dx);
			const s32 ady = std::abs(dy);
			const s32 steps = std::max(adx, ady);

			auto interpolate = [steps](u8 a, u8 b, s32 step) -> u8 {
				if (steps == 0) {
					return a;
				}
				const s32 value = (static_cast<s32>(a) * (steps - step) + static_cast<s32>(b) * step + steps / 2) / steps;
				return static_cast<u8>(std::clamp<s32>(value, 0, 255));
			};

			s32 x = x0;
			s32 y = y0;
			const s32 sx = (dx >= 0) ? 1 : -1;
			const s32 sy = (dy >= 0) ? 1 : -1;
			s32 err = adx - ady;

			for (s32 i = 0;; ++i) {
				if (x >= clip_left && x <= clip_right && y >= clip_top && y <= clip_bottom) {
					const Color color {
						interpolate(start_color.r, end_color.r, i),
						interpolate(start_color.g, end_color.g, i),
						interpolate(start_color.b, end_color.b, i),
					};
					const Color3 colors { color, color, color };
					draw_pixel<PixelRenderType::SHADED>(
						Position { static_cast<s16>(x), static_cast<s16>(y) },
						&colors, nullptr, BarycentricCoords { 1, 0, 0 }, 1, draw_flags
					);
				}
				if (x == x1 && y == y1) {
					break;
				}
				const s32 e2 = 2 * err;
				if (e2 >= -ady) {
					err -= ady;
					x += sx;
				}
				if (e2 <= adx) {
					err += adx;
					y += sy;
				}
			}
		}

		void Rasterizer::draw_line(const DrawCommand::Line &line) {
			const auto &gp0_cmd = m_gpu.gp0_cmd();
			if (gp0_cmd.empty()) {
				return;
			}

			auto is_terminator = [](u32 word) {
				return word == 0x55555555u || word == 0x50005000u;
			};

			const auto draw_flags = *(DrawCommand::Flags*)&line;
			const bool is_poly = line.is_poly();
			const bool is_shaded = line.shading == DrawCommand::Shading::Gouraud;
			const Color first_color = Color::from_gp0(gp0_cmd[0]);

			size_t index = 1;
			if (!is_poly) {
				if (is_shaded) {
					if (index + 3 > gp0_cmd.size()) {
						return;
					}
					const Position v0 = Position::from_gp0(gp0_cmd[index++]);
					const Color c1 = Color::from_gp0(gp0_cmd[index++]);
					const Position v1 = Position::from_gp0(gp0_cmd[index++]);
					draw_line_segment(v0, v1, first_color, c1, draw_flags);
				} else {
					if (index + 2 > gp0_cmd.size()) {
						return;
					}
					const Position v0 = Position::from_gp0(gp0_cmd[index++]);
					const Position v1 = Position::from_gp0(gp0_cmd[index++]);
					draw_line_segment(v0, v1, first_color, first_color, draw_flags);
				}
				return;
			}

			if (index >= gp0_cmd.size() || is_terminator(gp0_cmd[index])) {
				return;
			}
			Position previous = Position::from_gp0(gp0_cmd[index++]);
			Color previous_color = first_color;

			while (index < gp0_cmd.size() && !is_terminator(gp0_cmd[index])) {
				if (is_shaded) {
					if (index + 2 > gp0_cmd.size()) {
						break;
					}
					const Color next_color = Color::from_gp0(gp0_cmd[index++]);
					if (is_terminator(gp0_cmd[index])) {
						break;
					}
					const Position next = Position::from_gp0(gp0_cmd[index++]);
					draw_line_segment(previous, next, previous_color, next_color, draw_flags);
					previous = next;
					previous_color = next_color;
				} else {
					const Position next = Position::from_gp0(gp0_cmd[index++]);
					draw_line_segment(previous, next, previous_color, previous_color, draw_flags);
					previous = next;
				}
			}
		}

		PixelRenderType tex_page_col_to_render_type(u8 tex_page_colors) {
			switch (tex_page_colors) {
				case 0:
					return PixelRenderType::TEXTURED_PALETTED_4BIT;
				case 1:
					return PixelRenderType::TEXTURED_PALETTED_8BIT;
				case 2:
					return PixelRenderType::TEXTURED_16BIT;
				case 3:
					return PixelRenderType::TEXTURED_16BIT;
			}
			return PixelRenderType::SHADED; // unreachable
		}

	} // namespace rasterizer
} // namespace renderer
