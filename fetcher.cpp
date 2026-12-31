#include "stdafx.h"

#include "fetcher.h"
#include "personal_auth.h"
#include "jansson/jansson.h"
#include "http_status_util.h"
#include "interruptible_wait.h"
#include "exception.h"
#include "utils.h"
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
#include "tests/runner-live-search-telemetry.h"
#endif

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
// Stable, non-secret identity for protected native Discogs read-only requests.
char USER_AGENT[] = "User-Agent: foobar2000-discogger-protected-qa/1.0 (+https://github.com/lxsdd/foo_discogger)";
#else
char USER_AGENT[] = "User-Agent: <<user agent>>";
#endif

const double RL_AVG_THRESHOLD = 0.5;
const size_t RL_REMAINING_THRESHOLD = 30;

#include <iomanip>
#include <optional>
#include <ostream>
#include <iostream>
#include <cstdlib>
#include <cstring>

std::ostream& operator<<(std::ostream& os, std::chrono::nanoseconds ns)
{
	using namespace std::chrono;
	using days = duration<int, std::ratio<86400>>;
	auto d = duration_cast<days>(ns);
	ns -= d;
	auto h = duration_cast<hours>(ns);
	ns -= h;
	auto m = duration_cast<minutes>(ns);
	ns -= m;
	auto s = duration_cast<seconds>(ns);
	ns -= s;
	std::optional<t_uint32> fs_count;
	switch (os.precision()) {
	case 9: fs_count = (t_uint32)ns.count();
		break;
	case 6: fs_count = (t_uint32)duration_cast<microseconds>(ns).count();
		break;
	case 3: fs_count = (t_uint32)duration_cast<milliseconds>(ns).count();
		break;
	}

	char fill = os.fill('0');
	if (d.count())
		os << d.count() << "d ";
	if (d.count() || h.count())
		os << std::setw(2) << h.count() << ":";
	if (d.count() || h.count() || m.count())
		os << std::setw(d.count() || h.count() ? 2 : 1) << m.count() << ":";
	os << std::setw(d.count() || h.count() || m.count() ? 2 : 1) << s.count();
	if (fs_count.has_value())
		os << "." << std::setw(os.precision()) << fs_count.value();
	if (!d.count() && !h.count() && !m.count())
		os << "s";

	os.fill(fill);
	return os;
}

#if defined(DISCOGGER_RUNNER_MEDIA_QA)
long long Fetcher::runner_test_search_reuse() {
    using store_type = discogger_search::response_store;
    abort_callback_dummy cancel;
    fixture_requests = 0;
    const auto replay = [&] {
        auto owner = search_store();
        store_type::session batch(*owner, "fixture", cancel);
        for (int page = 1; page <= 20; ++page) {
            pfc::string8 params, body;
            params << "q=fixture&page=" << page;
            fetch_search_html("https://api.discogs.com/database/search", params, body, cancel);
            const auto expected = std::string("{\"results\":[1],\"pagination\":{},\"query\":\"") + params.c_str() + "\"}";
            if (expected != body.c_str()) throw std::runtime_error("Incorrect search replay");
            body = "";
        }
        batch.commit();
    };
    replay();
    if (fixture_requests != 20) throw std::runtime_error("Cold request count");
    const auto start = store_type::clock::now();
    replay();
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(store_type::clock::now() - start).count();
    if (fixture_requests != 20 || us >= 500000) throw std::runtime_error("Warm replay failed");
    clear_search_cache();
    replay();
    if (fixture_requests != 40) throw std::runtime_error("Refresh failed");
    fixture_requests = -1;
    // This isolated QA fetcher never sends a request during this probe.
    fixture_rate_attempts = 0;
    pfc::string8 body("stale");
    bool refused = false;
    const auto started_rate = GetTickCount64();
    try { fetch_html("https://example.invalid/", "", body, cancel, false); }
    catch (const http_429_exception&) { refused = true; }
    const int attempts = fixture_rate_attempts;
    fixture_rate_attempts = -1;
    if (!refused || attempts != 2 || body.get_length() || GetTickCount64() - started_rate < 2900)
        throw std::runtime_error("Retry-After or output invalidation failed");
    return us;
}
#endif

void Fetcher::fetch_search_html(const pfc::string8& url, const pfc::string8& params,
                                pfc::string8& html, abort_callback& abort) {
    auto owner = search_store();
    auto* batch = discogger_search::response_store::session::current(*owner);
    if (!batch || !discogger_search::public_search_endpoint(url.c_str())) {
        fetch_html(url, params, html, abort);
        return;
    }
    discogger_net::discard_failed_http_output([&] {
        abort.check();
        const std::string key = std::string(url.c_str()) + "?" + params.c_str();
        if (auto cached = batch->lookup(key)) {
            ++batch->memory_reads;
            html = cached->c_str();
            abort.check();
            return;
        }
        ++batch->network_reads;
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
        if (fixture_requests >= 0) {
            ++fixture_requests;
            html = "{\"results\":[1],\"pagination\":{},\"query\":\"";
            html << params << "\"}";
        } else
#endif
        fetch_html(url, params, html, abort);
        // Some preview errors are contained by callers. Never admit an
        // error envelope, corrupt JSON or an unrelated entity as a hit.
        const std::string_view endpoint(url.c_str());
        json_error_t error{};
        auto* root = json_loadb(html.c_str(), html.get_length(), 0, &error);
        bool valid = json_is_object(root);
        if (valid && endpoint == "https://api.discogs.com/database/search") {
            valid = json_is_array(json_object_get(root, "results")) &&
                    json_is_object(json_object_get(root, "pagination"));
        } else if (valid) {
            auto* id = json_object_get(root, "id");
            valid = json_is_integer(id) && json_integer_value(id) > 0 &&
                endpoint.substr(endpoint.rfind('/') + 1) == std::to_string(json_integer_value(id));
        }
        if (root) json_decref(root);
        abort.check();
        if (valid) batch->stage(key, std::string_view(html.c_str(), html.get_length()));
        else batch->reject();
    }, [&] { batch->reject(); html = ""; });
}

void Fetcher::fetch_html(const pfc::string8 &url, const pfc::string8 &params, pfc::string8 &html, abort_callback &p_abort, bool use_oauth) {
    discogger_net::discard_failed_http_output([&] {
        pfc::array_t<t_uint8> buffer;
        fetch_url(url, params, buffer, p_abort, use_oauth, "application/xml");
        p_abort.check();
        html = pfc::string8((char*)buffer.get_ptr(), buffer.get_size());
    }, [&] { html = ""; });
}

void Fetcher::fetch_url(const pfc::string8 &url, const pfc::string8 &params, pfc::array_t<t_uint8> & out, abort_callback &p_abort, bool use_oauth, const pfc::string8 &content_type) {
    discogger_net::discard_failed_http_output([&] {
        fetch_url_impl(url, params, out, p_abort, use_oauth, content_type);
        p_abort.check();
    }, [&] { out.set_size(0); });
}

void Fetcher::fetch_url_impl(const pfc::string8 &url, const pfc::string8 &params, pfc::array_t<t_uint8> & out, abort_callback &p_abort, bool use_oauth, const pfc::string8 &content_type) {

    // Cancellation is not a successful, empty HTTP response. A caller may
    // reuse its output buffer, so invalidate it before checking the abort.
    // Propagate exception_aborted to the modeless task just like later I/O.
    out.set_size(0);
    p_abort.check();

	pfc::string8 msg_average;
	pfc::string8 status;
	pfc::string8 request_url = "";
	pfc::string8 clean_url(url);

	if (!url.get_length()) {
		foo_discogs_exception e;
		e << "(empty url)";
		pfc::string8 log_msg("trying to fetch empty url");
		throw e;
		return;
	}

	if (params.get_length()) clean_url << "?" << params;
    const bool use_api = discogger_net::is_discogs_api_url(url.c_str());
	use_oauth &= use_api;

    // Classify full-resolution artwork, excluding small preview thumbnails.
    // This must remain separate from the API rate-limit classification.
    const bool isImageUrl = discogger_net::should_throttle_discogs_image(url.c_str());

    unsigned throttle_wait = 0;
    // RATE_PREPARE_BEGIN: keep state transactions short and cancellable.
    {
        auto rate_lock = discogger_net::interruptible_lock(m_rate_mutex, p_abort);
        if (isImageUrl) {

            time_t currentTime;
            struct tm* localTime;

            time(&currentTime);
            localTime = localtime(&currentTime);

            const size_t Min = static_cast<size_t>(localTime->tm_min);

            m_ratelimit_max = 60/3;
            m_ratelimit_threshold = 30/3;

            if (!use_api) {
                m_ratelimit_max = 20;
                if (m_ratelimit_remaining > m_ratelimit_max) {
                    m_ratelimit_remaining = m_ratelimit_max;
                }
                else if (Min != m_current_minute) {
                    m_ratelimit_remaining = m_ratelimit_max;
                }
                else if (m_ratelimit_remaining == 0) {
                    // Keep exhausted counters at zero; never wrap the unsigned value.
                    m_ratelimit_remaining = 0;
                }
            }
            m_current_minute = Min;
        }
        else {
            m_ratelimit_max = 60;
            m_ratelimit_threshold = 30;
        }

        if (use_api || isImageUrl) {
            chrono::steady_clock::time_point time_now = chrono::steady_clock::now();
            chrono::duration<double> time_span = time_now - m_last_fetch;

            m_fetch_wait_rolling_avg = ROLLING_AVG_ALPHA * time_span.count() + (1.0 - ROLLING_AVG_ALPHA) * m_fetch_wait_rolling_avg;
            m_fetch_wait_rolling_avg = (std::min)(m_fetch_wait_rolling_avg, 1.0);

            //record time
            m_last_fetch = time_now;

            //log: average and last delta
            if (time_span != chrono::steady_clock::duration::zero()) {
                msg_average << "Lapse: ";
                //double microsecs = time_span.count();
                pfc::string8 msg_delta;
                if (m_throttle_delta) {
                    std::stringstream human_read_time;
                    human_read_time.precision(2);
                    human_read_time << std::fixed << m_throttle_delta;
                    msg_delta << " (+ " << human_read_time.str().c_str();
                    msg_delta << ")";
                }

                std::stringstream human_read_time;
                human_read_time << std::setprecision(3) << time_span.count();
                msg_average << pfc::string8(human_read_time.str().c_str()) << msg_delta;
            }


            //reset when rate remaining reaches max m_value again
            m_ratelimit_cruise &= (m_ratelimit_remaining < m_ratelimit_max); //60

            m_ratelimit_cruise |= isImageUrl;


            //apply delta/set cruise mode
            if (m_ratelimit_cruise ||
                (m_fetch_wait_rolling_avg < discogger_net::discogs_rate_interval(m_ratelimit_max) && m_ratelimit_remaining <= m_ratelimit_threshold)) {

                m_ratelimit_cruise = true;

                chrono::duration<double, std::milli> time_span_milli = time_span;
                double sleep_base = m_ratelimit_remaining < (m_ratelimit_max / 6) ? 5000 : m_ratelimit_remaining < (m_ratelimit_max / 3) ? 2000 : 1000;
                m_throttle_delta = (std::max)(sleep_base - (isImageUrl ? 0 : time_span_milli.count()), 0.0);

                throttle_wait = static_cast<unsigned>(m_throttle_delta);
            }
            else {
                m_throttle_delta = 0;
            }
        }
    }
    // RATE_PREPARE_END
    log_msg("Discogs HTTP request (URL and query redacted).");
    if (use_oauth) log_msg("Url OAuth enabled");
    if (use_api || isImageUrl) log_msg(msg_average);
    if (throttle_wait) discogger_net::interruptible_wait(throttle_wait, p_abort);

	try {
		int tries = 1; //3x on error loading resource

		while (1) {
            // Reject before creating a request; a refusal by this local gate
            // is not a new server response and must not extend its deadline.
            p_abort.check();
            if (use_api && m_api_cooldown.blocked()) throw http_429_exception();
            pfc::string8 retry_after_header;
            bool api_cooldown_refused = false;
			try {
                p_abort.check();
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
                if (fixture_rate_attempts >= 0) {
                    retry_after_header = ++fixture_rate_attempts == 1 ? "3" : "3600";
                    throw http_429_exception();
                }
#endif
                // A failed request and its response stream are never reused.
				const http_request::ptr request = client->create_request("GET");

				//OAuth header
				if (use_oauth) {
					request->add_header(oauth_sign_url_header(url, params));
				}

				//Accept-Encoding header
				request->add_header(dllinflateInit2 != NULL ? "Accept-Encoding: gzip, deflate" : "Accept-Encoding: identity");

				//Accept user User-Agent and header
				request->add_header(USER_AGENT);
				pfc::string8 accept_header;
				accept_header << "Accept: " << content_type;
				request->add_header(accept_header);



				file::ptr f;
                p_abort.check();
                if (use_api && m_api_cooldown.blocked()) {
                    api_cooldown_refused = true;
                    throw http_429_exception();
                }
				f = request->run_ex(clean_url.get_ptr(), p_abort);

				http_reply::ptr r;
				f->service_query_t(r);
				pfc::string8 status;
				r->get_status(status);

                pfc::string8 msg_ratelimits;
                // RATE_REPLY_BEGIN: no transport, sleeping or logging under this lock.
                {
                    auto rate_lock = discogger_net::interruptible_lock(m_rate_mutex, p_abort);
                    pfc::string8 rate_header_buffer;

                    if (r->get_http_header("X-Discogs-Ratelimit", rate_header_buffer)) {
                        std::size_t parsed = 0;
                        if (discogger_net::parse_discogs_rate_header(
                                rate_header_buffer.c_str(), 600, parsed, false)) {
                            m_ratelimit_max = parsed;
                            m_ratelimit_threshold = discogger_net::discogs_rate_threshold(parsed);
                            if (m_ratelimit_remaining > parsed) m_ratelimit_remaining = parsed;
                            msg_ratelimits << "RL: " << parsed;
                        }
                    }
                    if (r->get_http_header("X-Discogs-Ratelimit-Used", rate_header_buffer)) {
                        msg_ratelimits << " - Used: " << rate_header_buffer;
                    }
                    if (r->get_http_header("X-Discogs-Ratelimit-Remaining", rate_header_buffer)) {
                        std::size_t parsed = 0;
                        if (discogger_net::parse_discogs_rate_header(
                                rate_header_buffer.c_str(), m_ratelimit_max, parsed)) {
                            m_ratelimit_remaining = parsed;
                            msg_ratelimits << " - RMNG: " << parsed;
                        }
                    }

                    if (isImageUrl && !use_api) {
                        m_ratelimit_max = 20;
                        m_ratelimit_remaining = discogger_net::consume_discogs_rate(m_ratelimit_remaining);
                        msg_ratelimits << "RL: " << m_ratelimit_max;
                        msg_ratelimits << " - Used: " << m_ratelimit_max - m_ratelimit_remaining;
                        msg_ratelimits << " - RMNG: " << m_ratelimit_remaining;
                    }

                    if (m_throttle_delta) {
                        std::stringstream human_read_time;
                        human_read_time << std::setprecision(3) << m_throttle_delta;
                        if (msg_ratelimits.get_length()) {
                            msg_ratelimits << " - Throttle engaged (" << pfc::string8(human_read_time.str().c_str()) << "\xCE\xBCs)";
                        }
                        else {
                            msg_ratelimits << "Image Throttle engaged (" << pfc::string8(human_read_time.str().c_str()) << "\xCE\xBCs)";
                        }
                    }

                    if (!msg_ratelimits.length()) {
                        m_ratelimit_remaining = m_ratelimit_threshold; //if rate info is empty reset to threshold
                    }
                }
                // RATE_REPLY_END
                if (msg_ratelimits.length()) log_msg(msg_ratelimits);

				// Parse the actual HTTP status before considering query-specific hints.
				// In particular, Discogs search requests must retain 429 so the
				// existing rate-limit retry path remains reachable.
				const int error_code = discogger_net::parse_http_status_code(status.c_str());
				if (error_code != 200) {
					const bool is_search = url.find_first("search") != SIZE_MAX;
					pfc::string8 msg_status;
					msg_status << (is_search ? "Search HTTP error status: " : "HTTP error status: ") << error_code;
					log_msg(msg_status);
					switch (error_code) {
					case 404:
						throw http_404_exception();
					case 401:
						if (is_search) throw http_401_Search_exception();
						throw http_401_exception();
					case 429:
                        r->get_http_header("Retry-After", retry_after_header);
						throw http_429_exception();
					case 0:
						throw http_exception(0, "Malformed HTTP status line");
					default:
						if (discogger_net::retryable_discogs_server_status(error_code))
                            r->get_http_header("Retry-After", retry_after_header);
                        throw http_exception(error_code);
					}
				}

				pfc::string8 reply_content_type;
				f->get_content_type(reply_content_type);
				if (reply_content_type.is_empty()) {
					out.set_size(0);
					throw network_exception("Error reading network response.");
				}

                // Shared bounded reader retains the inclusive cap and requires EOF.
                if (!discogger_net::read_bounded_http_stream(out,
                        [&](void* destination, size_t bytes) {
                            return f->read(destination, bytes, p_abort);
                        }, [&] { p_abort.check(); }))
                    throw network_exception("Discogs response exceeds the 64 MiB safety limit.");
                pfc::string8 declared_length;
                r->get_http_header("Content-Length", declared_length);
                if (!discogger_net::validate_response_length(out, declared_length.c_str()))
                    throw network_exception("Incomplete or invalid HTTP response length.");

				// see if we must unzip buffer
				if (out.get_size() >= 6 && out[0] == 0x1f && out[1] == 0x8b) {
					pfc::array_t<t_uint8> unzipped;
					const size_t decoded_size = pfc::decode_little_endian<t_uint32>(out.get_ptr() + out.get_size() - 4);
                    if (!discogger_net::acceptable_http_decoded_size(decoded_size))
                        throw network_exception("Discogs gzip response exceeds the 64 MiB decoded safety limit.");
                    unzipped.set_size(decoded_size);
					uLongf destLen = unzipped.get_size();
					int state = myUncompress(unzipped.get_ptr(), &destLen, out.get_ptr(), out.get_size());
					// The gzip trailer declares the expected decoded size. Do not
                    // accept a short successful inflate in Release builds.
                    if (state != Z_OK || destLen != unzipped.get_size())
                        throw network_exception("Invalid or truncated gzip response.");
					out = unzipped;
				}
                // Cancellation after EOF/decode still invalidates publication.
                p_abort.check();
				break;
			}
			catch (http_429_exception) {
                // Previously 20 retries waited over 400 seconds, including
                // requests made against a server-provided longer cooldown.
                // Respect bounded numeric Retry-After; fail closed on
                // unsupported/oversized values and preserve cancellation.
                const unsigned delay = discogger_net::discogs_429_retry_delay_ms(
                    static_cast<unsigned>(tries), retry_after_header.c_str());
                out.set_size(0);
                if (api_cooldown_refused) throw; // no response observed
                if (use_api) m_api_cooldown.observe_429(retry_after_header.c_str(), delay);
                if (!delay) throw;
                log_msg("Discogs HTTP 429; bounded retry (URL redacted).");
                discogger_net::interruptible_wait(delay, p_abort);
            }
			catch (const http_exception& e) {
                // Retry only transient HTTP 5xx for the existing idempotent
                // GET. Fail closed after two bounded, cancellation-aware
                // delays; do not mask 401/403/404 or replace 429 handling.
                const unsigned delay = discogger_net::server_retry_delay_ms(
                    static_cast<unsigned>(tries), retry_after_header.c_str());
                if (!discogger_net::retryable_discogs_server_status(e.get_status()) ||
                    delay == 0) throw;
                out.set_size(0);
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
                discogger_live_search_qa::http_server_retries.fetch_add(1);
#endif
                log_msg("Transient Discogs server failure; retrying bounded GET (status only).");
                discogger_net::interruptible_wait(delay, p_abort);
            }
            catch (foobar2000_io::exception_io &) {

				out.set_size(0); // Drop partial response before retry.
                if (tries > 5) throw;

				// Host transport errors may contain the fully signed OAuth URL.
                // Never send raw SDK exception text to diagnostics.
				pfc::string8 error_msg;
                error_msg << "Network transport error (URL redacted). Retrying: " << tries;

				log_msg(error_msg);

				discogger_net::interruptible_wait(2000u * (tries > 1 ? 2 : 1), p_abort);
			}
			tries++;
		}
	}
	catch (exception_aborted) {
		throw;
	}
	catch (foo_discogs_exception &) {
        // No raw query strings, decoded URLs or OAuth signatures in logs/errors.
        log_msg("Discogs request failed (URL redacted).");
        throw;
    }
	catch (const foobar2000_io::exception_io &) {
        log_msg("Discogs transport retries exhausted (URL redacted).");
        throw network_exception("Discogs network transport failed; check connectivity and retry.");
    }
	catch (const std::exception&) {
        // The previous handler swallowed this exception and exposed any
        // partially downloaded bytes as a successful response.
        out.set_size(0);
        log_msg("Discogs request failed unexpectedly (details redacted).");
        throw network_exception("Discogs request failed; response discarded.");
    }
	catch (...) {
        out.set_size(0);
        log_msg("Discogs request failed with unknown error (details redacted).");
        throw network_exception("Unknown Discogs network failure; response discarded.");
    }
}

void Fetcher::fetch_html_simple_log(const pfc::string8& url, const pfc::string8& params, pfc::string8& html, abort_callback& p_abort, bool throw_abort, const pfc::string8& content_type) {

	// This best-effort request must never hand partial or previously returned
    // HTTP data to the artwork preview after a size, decode, or network error.
    html = "";
	pfc::array_t<t_uint8> buffer;

	pfc::string8 status;
	pfc::string8 request_url = "";
	pfc::string8 clean_url(url);

	if (params.get_length()) clean_url << "?" << params;

	log_msg("Discogs HTTP request (URL and query redacted).");

	try {
		int tries = 1; //3x on error loading resource
		file::ptr f;

		while (1) {

			try {
                p_abort.check();
                // A failed request and its response stream are never reused.
				const http_request::ptr request = client->create_request("GET");

				//HEADERS
				//Accept-Encoding header
				request->add_header(dllinflateInit2 != NULL ? "Accept-Encoding: gzip, deflate" : "Accept-Encoding: identity");

				//Accept user User-Agent and header
				request->add_header(USER_AGENT);
				pfc::string8 accept_header;
				accept_header << "Accept: " << content_type;
				request->add_header(accept_header);

				//END HEADERS



				f = request->run_ex(clean_url.get_ptr(), p_abort);

				http_reply::ptr r;
				f->service_query_t(r);
				pfc::string8 status;
				r->get_status(status);

				pfc::string8 debug_keep_alive;
				r->get_http_header("Connection", debug_keep_alive);

				// check status (applies only to request->run_ex)

                // This best-effort preview path used to merely log a 404,
                // 429 or partial HTTP response, then expose its body as if
                // artwork/JSON had been fetched successfully. Reject it before
                // reading any bytes; do not retry an unchanged bad status.
                if (!discogger_net::usable_preview_http_response(status.c_str())) {
                    buffer.set_size(0);
                    pfc::string8 message;
                    message << "Preview HTTP response rejected (status "
                            << discogger_net::parse_http_status_code(status.c_str()) << ").";
                    log_msg(message);
                    break;
                }

				//Sleep(1000);

				pfc::string8 reply_content_type;
				f->get_content_type(reply_content_type);
				if (reply_content_type.is_empty()) {
					buffer.set_size(0);
					log_msg("Error reading network response.");
					break;
				}

                // Shared bounded reader retains the inclusive cap and requires EOF.
                if (!discogger_net::read_bounded_http_stream(buffer,
                        [&](void* destination, size_t bytes) {
                            return f->read(destination, bytes, p_abort);
                        }, [&] { p_abort.check(); }))
                    throw network_exception("Discogs response exceeds the 64 MiB safety limit.");
                pfc::string8 declared_length;
                r->get_http_header("Content-Length", declared_length);
                if (!discogger_net::validate_response_length(buffer, declared_length.c_str()))
                    throw network_exception("Incomplete or invalid HTTP response length.");

				// see if we must unzip buffer
				if (buffer.get_size() >= 6 && buffer[0] == 0x1f && buffer[1] == 0x8b) {
					pfc::array_t<t_uint8> unzipped;
					const size_t decoded_size = pfc::decode_little_endian<t_uint32>(buffer.get_ptr() + buffer.get_size() - 4);
                    if (!discogger_net::acceptable_http_decoded_size(decoded_size))
                        throw network_exception("Discogs gzip response exceeds the 64 MiB decoded safety limit.");
                    unzipped.set_size(decoded_size);
					uLongf destLen = unzipped.get_size();
					int state = myUncompress(unzipped.get_ptr(), &destLen, buffer.get_ptr(), buffer.get_size());
					// Preview fetches must not return compressed bytes as if they
                    // were decoded artwork after a failed inflate.
                    if (state != Z_OK || destLen != unzipped.get_size()) {
                        buffer.set_size(0);
                        log_msg("Invalid or truncated gzip preview response.");
                        break;
                    }
					buffer = unzipped;
				}

				break;
			}
			catch (foobar2000_io::exception_io&) {

				buffer.set_size(0); // Drop partial response before retry.
                if (tries > 5) throw;

				// Host transport errors may contain the fully signed OAuth URL.
                // Never send raw SDK exception text to diagnostics.
				pfc::string8 error_msg;
                error_msg << "Network transport error (URL redacted). Retrying: " << tries;
				log_msg(error_msg);
				discogger_net::interruptible_wait(2000u * (tries > 1 ? 2 : 1), p_abort);
			}
			tries++;
		}
	}
	catch (exception_aborted) {
        buffer.set_size(0);
		if (throw_abort)
			throw;
	}
	catch (foo_discogs_exception&) {
        buffer.set_size(0);
        log_msg("Discogs preview request failed (URL redacted).");
    }
	catch (const foobar2000_io::exception_io&) {
        buffer.set_size(0);
        log_msg("Discogs preview transport retries exhausted (URL redacted).");
        throw network_exception("Discogs preview network transport failed.");
    }
	catch (const std::exception&) {
        buffer.set_size(0);
        log_msg("Discogs preview request failed unexpectedly (details redacted).");
    }
	catch (...) {
        buffer.set_size(0);
        log_msg("Unknown Discogs preview request failure (details redacted).");
    }

	html = pfc::string8((char*)buffer.get_ptr(), buffer.get_size());
}

static bool valid_identity(const char* body) {
    json_error_t error{};
    auto* root = json_loads(body, 0, &error);
    auto* id = json_is_object(root) ? json_object_get(root, "id") : nullptr;
    const bool valid = json_is_integer(id) && json_integer_value(id) > 0;
    if (root) json_decref(root);
    return valid;
}

void Fetcher::set_oauth(const pfc::string8 &token, const pfc::string8 &token_secret) {
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
	// Test-only process-memory OAuth injection. Never compile secrets into the DLL,
	// write them to a profile, or enable this path in production component builds.
	const char* runner = std::getenv("GITHUB_ACTIONS");
	const char* key = std::getenv("DISCOGS_OAUTH_CONSUMER_KEY");
	const char* secret = std::getenv("DISCOGS_OAUTH_CONSUMER_SECRET");
	const char* access = std::getenv("DISCOGS_OAUTH_ACCESS_TOKEN");
	const char* access_secret = std::getenv("DISCOGS_OAUTH_TOKEN_SECRET");
	const bool any = (key && *key) || (secret && *secret) ||
		(access && *access) || (access_secret && *access_secret);
	const bool all = (key && *key) && (secret && *secret) &&
		(access && *access) && (access_secret && *access_secret);
	if (any && (!all || !runner || std::strcmp(runner, "true") != 0)) {
		throw foo_discogs_exception("Incomplete or unauthorized runner OAuth configuration.");
	}
    if (all) {
        std::lock_guard<std::mutex> lock(m_oauth_mutex);
        auto next = std::make_shared<oauth_state>(key, secret, access, access_secret);
        m_oauth_state = std::move(next);
        request_token.reset();
        m_request_attempt.reset();
        return;
    }
#endif
    std::lock_guard<std::mutex> lock(m_oauth_mutex);
    auto next = std::make_shared<oauth_state>(CONSUMER_KEY, CONSUMER_SECRET, token, token_secret);
    m_oauth_state = std::move(next);
    request_token.reset();
    m_request_attempt.reset();
}

void Fetcher::init_oauth() {
    std::lock_guard<std::mutex> lock(m_oauth_mutex);
    auto current = m_oauth_state;
    auto next = current ? std::make_shared<oauth_state>(current->consumer.key(), current->consumer.secret(),
                                                      current->token, current->secret)
                        : std::make_shared<oauth_state>(CONSUMER_KEY, CONSUMER_SECRET, "", "");
    m_oauth_state = std::move(next);
    request_token.reset();
    m_request_attempt.reset();
}

void Fetcher::update_oauth(const pfc::string8 &token, const pfc::string8 &token_secret) {
    std::lock_guard<std::mutex> lock(m_oauth_mutex);
    auto current = m_oauth_state;
    if (current && token == current->token && token_secret == current->secret) return;
    auto next = current ? std::make_shared<oauth_state>(current->consumer.key(), current->consumer.secret(),
                                                      token, token_secret)
                        : std::make_shared<oauth_state>(CONSUMER_KEY, CONSUMER_SECRET, token, token_secret);
    m_oauth_state = std::move(next);
    request_token.reset();
    m_request_attempt.reset();
}

void Fetcher::test_oauth(const pfc::string8 &token, const pfc::string8 &token_secret, abort_callback &p_abort) {
    // Exercise the same header and HTTPS transport as search, without
    // changing the current account, its response cache or its pending PIN.
    Fetcher probe;
    probe.update_oauth(token, token_secret);
    pfc::string8 html;
    probe.fetch_html("https://api.discogs.com/oauth/identity", "", html, p_abort, true);
    p_abort.check();
    if (!valid_identity(html.get_ptr()))
        throw network_exception("Discogs returned no account identity.");
}

pfc::string8 Fetcher::oauth_sign_url_header(const pfc::string8& url, const pfc::string8& params) {
    std::lock_guard<std::mutex> lock(m_oauth_mutex);
    auto state = m_oauth_state;
    if (!state) throw network_exception("OAuth is not initialized.");
    if (std::string_view(state->secret.get_ptr()) == discogger_auth::marker) {
        if (!discogger_net::is_discogs_api_url(url.get_ptr()))
            throw network_exception("Blocked credentials outside Discogs API.");
        const auto header = discogger_auth::header(state->token.get_ptr());
        if (header.empty()) throw network_exception("Cannot unlock token. Replace it in Discogger > Account.");
        return header.c_str();
    }
    pfc::string8 signed_url(url);
    if (params.get_length()) signed_url << "?" << params;
    return state->client->getFormattedHttpHeader(OAuth::Http::Get, signed_url.get_ptr()).c_str();
}

pfc::string8 Fetcher::get_oauth_authorize_url(abort_callback &p_abort) {
    p_abort.check();
    std::shared_ptr<oauth_state> state;
    auto attempt = std::make_shared<const char>(char{});
    pfc::string8 oauth_query_str;
    {
        std::lock_guard<std::mutex> lock(m_oauth_mutex);
        state = m_oauth_state;
        if (!state) throw network_exception("OAuth is not initialized.");
        OAuth::Client oa(&state->consumer);
        oauth_query_str = oa.getURLQueryString(OAuth::Http::Get, REQUEST_TOKEN_URL).c_str();
        m_request_attempt = attempt;
        request_token.reset();
    }
    pfc::string8 html;
    fetch_html(REQUEST_TOKEN_URL, oauth_query_str, html, p_abort, false);
    p_abort.check();
    log_msg("OAuth request-token response received (redacted).");
    // Contains credentials: neither the response nor signed query is logged.
    OAuth::Token parsed = OAuth::Token::extract(html.get_ptr());
    auto next = std::make_shared<OAuth::Token>(parsed.key(), parsed.secret());
    pfc::string8 auth_url;
    auth_url << AUTHORIZE_URL << "?oauth_token=" << next->key().c_str();
    {
        std::lock_guard<std::mutex> lock(m_oauth_mutex);
        p_abort.check();
        if (state != m_oauth_state || attempt != m_request_attempt)
            throw network_exception("OAuth authorization changed; request a fresh PIN.");
        request_token = std::move(next);
    }
    return auth_url;
}

OAuth::Token * Fetcher::generate_oauth(pfc::string8 &code, abort_callback &p_abort) {
    p_abort.check();
    std::shared_ptr<oauth_state> state;
    std::shared_ptr<OAuth::Token> request;
    pfc::string8 oauth_query_str;
    {
        std::lock_guard<std::mutex> lock(m_oauth_mutex);
        state = m_oauth_state;
        request = request_token;
        if (!request) return nullptr;
        if (!state) throw network_exception("OAuth is not initialized.");
        // PIN belongs to this exchange, never mutate a shared request token.
        OAuth::Token pinned(request->key(), request->secret(), code.get_ptr());
        OAuth::Client oa(&state->consumer, &pinned);
        oauth_query_str = oa.getURLQueryString(OAuth::Http::Get, ACCESS_TOKEN_URL, "", true).c_str();
    }
    pfc::string8 html;
    fetch_html(ACCESS_TOKEN_URL, oauth_query_str, html, p_abort, false);
    p_abort.check();
    log_msg("OAuth access-token response received (redacted).");
    OAuth::KeyValuePairs data = OAuth::ParseKeyValuePairs(html.get_ptr());
    OAuth::Token parsed = OAuth::Token::extract(data);
    auto generated = std::make_unique<OAuth::Token>(parsed.key(), parsed.secret());
    {
        std::lock_guard<std::mutex> lock(m_oauth_mutex);
        p_abort.check();
        if (state != m_oauth_state || request != request_token)
            throw network_exception("OAuth authorization changed; request a fresh PIN.");
    }
    return generated.release();
}
