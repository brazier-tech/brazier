/*
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Gleb Safyannikov
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of brazier.
 *
 * brazier is free software; you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * brazier is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with brazier; if not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <boost/beast/http.hpp>

namespace brazier {

	namespace beast = boost::beast;
	namespace http = beast::http;

	/** @brief HTTP GET method constant used by route registration macros. */
	constexpr auto GET = http::verb::get;
	/** @brief HTTP POST method constant used by route registration macros. */
	constexpr auto POST = http::verb::post;
	/** @brief HTTP PUT method constant used by route registration macros. */
	constexpr auto PUT = http::verb::put;
	/** @brief HTTP PATCH method constant used by route registration macros. */
	constexpr auto PATCH = http::verb::patch;
	/** @brief HTTP DELETE method constant; suffixed to avoid the DELETE macro. */
	constexpr auto DELETE_ = http::verb::delete_;
	/** @brief HTTP OPTIONS method constant, used by the CORS route macro. */
	constexpr auto OPTIONS = http::verb::options;

}