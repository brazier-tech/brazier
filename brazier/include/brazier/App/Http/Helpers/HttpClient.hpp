/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <string>
#include <chrono>
#include <regex>
#include <iomanip>
#include <sstream>
#include <cctype>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/asio/this_coro.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl/ssl_stream.hpp>
#include <boost/beast/version.hpp>
#include <nlohmann/json.hpp>
#include <brazier/log/Logger.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/cancel_after.hpp>

namespace brazier {

    namespace beast = boost::beast;
    namespace http = beast::http;
    namespace net = boost::asio;
    namespace ssl = net::ssl;
    using tcp = net::ip::tcp;
    using Response = http::response<http::string_body>;
    using Request = http::request<http::string_body>;

    /**
     * @brief An asynchronous HTTP/HTTPS client based on Boost.Beast and Boost.Asio.
     *
     * This client provides coroutine-based methods for performing common HTTP
     * operations (GET, POST, PUT, DELETE) over both plain TCP and TLS connections.
     *
     * It automatically handles timeouts for all phases of the request (connect,
     * write, read) using `boost::asio::cancel_after`.
     *
     * @warning This class is **not** thread-safe. The internal SSL context (`ctx_`)
     * and request state should not be shared across multiple threads simultaneously.
     * For concurrent requests, create a separate `HttpClient` instance per thread/coroutine.
     */
    class HttpClient {
    public:
        /** @brief Alias for the JSON library used for request/response bodies. */
        using json = nlohmann::json;

        /**
         * @brief Constructs a new HttpClient.
         *
         * Initializes the TLS context with default verify paths and enables peer verification.
         */
        HttpClient();

        // Disable copying (due to SSL context)
        HttpClient(const HttpClient&) = delete;
        HttpClient& operator=(const HttpClient&) = delete;

        // Allow moving
        HttpClient(HttpClient&&) = default;
        HttpClient& operator=(HttpClient&&) = default;

        /** @brief Default destructor. */
        ~HttpClient() = default;

        /**
         * @brief Performs an asynchronous HTTP GET request.
         *
         * @param url The target URL.
         * @param body Optional JSON payload to be converted into URL query parameters.
         * @return An awaitable yielding the HTTP Response.
         * @throws std::runtime_error on URL parse error, DNS failure, or timeout.
         */
        net::awaitable<Response> get(const std::string& url, const json& body = json{});

        /**
         * @brief Performs an asynchronous HTTP POST request.
         *
         * @param url The target URL.
         * @param body JSON payload to be sent as the request body.
         * @return An awaitable yielding the HTTP Response.
         * @throws std::runtime_error on URL parse error, DNS failure, or timeout.
         */
        net::awaitable<Response> post(const std::string& url, const json& body);

        /**
         * @brief Performs an asynchronous HTTP PUT request.
         *
         * @param url The target URL.
         * @param body JSON payload to be sent as the request body.
         * @return An awaitable yielding the HTTP Response.
         * @throws std::runtime_error on URL parse error, DNS failure, or timeout.
         */
        net::awaitable<Response> put(const std::string& url, const json& body);

        /**
         * @brief Performs an asynchronous HTTP DELETE request.
         *
         * @param url The target URL.
         * @param body Optional JSON payload (rarely used for DELETE, but supported).
         * @return An awaitable yielding the HTTP Response.
         * @throws std::runtime_error on URL parse error, DNS failure, or timeout.
         */
        net::awaitable<Response> del(const std::string& url, const json& body = json{});

        /**
         * @brief Sets the timeout for network operations.
         *
         * This timeout applies individually to connection establishment, write, and read phases.
         *
         * @param timeout The timeout duration. Must be strictly positive.
         * @throws std::invalid_argument if the timeout is zero or negative.
         */
        void set_timeout(const std::chrono::milliseconds& timeout);

        /**
         * @brief Checks if the response status code indicates success (2xx).
         *
         * @param res The HTTP response to check.
         * @return true if the status is in the range [200, 299], false otherwise.
         */
        bool is_success(const Response& res) const;

        /**
         * @brief Enables or disables SSL certificate verification.
         *
         * @warning Disabling verification makes the client vulnerable to Man-In-The-Middle
         * attacks. Use `set_verify_ssl(false)` only in controlled test environments.
         *
         * @param verify Set to `true` to enable peer verification, `false` to disable.
         */
        void set_verify_ssl(bool verify);

    private:
        /** @brief The shared TLS context for HTTPS connections. */
        ssl::context ctx_;

        /** @brief Default timeout applied to all network operations. */
        std::chrono::milliseconds timeout_ = std::chrono::seconds(30);

        /** @brief Flag indicating whether SSL verification is enabled. */
        bool verify_ssl_ = true;

        /**
         * @brief Parsed components of a URL.
         */
        struct UrlParts {
            std::string protocol;
            std::string host;
            std::string port;
            std::string path;
            std::string query;
        };

        /**
         * @brief Parses a full URL string into its constituent parts.
         * @param url The URL string to parse.
         * @return A populated UrlParts structure.
         * @throws std::runtime_error if the URL format is invalid.
         */
        UrlParts parse_url(const std::string& url);

        /**
         * @brief Routes the request to either the HTTP or HTTPS implementation based on the URL scheme.
         */
        net::awaitable<Response> send_request(const std::string& url, http::verb method, const json& body);

        /**
         * @brief Executes an unencrypted HTTP request.
         */
        net::awaitable<Response> send_http_request(const UrlParts& url_parts, http::verb method, const json& body);

        /**
         * @brief Executes an encrypted HTTPS request using TLS.
         */
        net::awaitable<Response> send_https_request(const UrlParts& url_parts, http::verb method, const json& body);

        /**
         * @brief Populates standard HTTP headers (Host, User-Agent, Accept).
         */
        void setup_common_headers(Request& req, const std::string& host);

        /**
         * @brief Converts a JSON object into a URL-encoded query string.
         * @throws std::runtime_error if the JSON object is not an object (e.g., it's an array).
         */
        std::string json_to_query_string(const json& j);

        /**
         * @brief URL-encodes a string value (percent-encoding).
         */
        std::string encode_url(const std::string& value);

    };

}