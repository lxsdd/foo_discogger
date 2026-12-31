#pragma once

#include "exception.h"
#include "discogger_search_responses.h"
#include "discogger_api_cooldown.h"
#include "liboauthcpp\liboauthcpp.h"
#include <chrono>
#include <mutex>
#include <memory>

#define CONSUMER_KEY "<<key>>"
#define CONSUMER_SECRET "<<consumer_secret>>"
#define REQUEST_TOKEN_URL "https://api.discogs.com/oauth/request_token"
#define AUTHORIZE_URL "https://www.discogs.com/oauth/authorize"
#define ACCESS_TOKEN_URL "https://api.discogs.com/oauth/access_token"

#define ROLLING_AVG_ALPHA (0.1/5)

namespace chrono = std::chrono;

class network_exception : public foo_discogs_exception
{
public:
	network_exception() : foo_discogs_exception("Network Exception") {}
	network_exception(const char* msg) : foo_discogs_exception(msg) {}
};


class http_exception : public network_exception
{
protected:
	const int status;
public:
	http_exception() : status(0) {}
	http_exception(int s) : network_exception("HTTP Error"), status(s) {
		(*this) << s ;
	}
	http_exception(int s, const char* msg) : network_exception(msg), status(s) {}
	int get_status() const {
		return status;
	}
};


class http_404_exception : public http_exception
{
public:
	http_404_exception() : http_exception(404, "Page Deleted or Missing (404)") {}
};


class http_401_exception : public http_exception
{
public:
	http_401_exception() : http_exception(401, "Discogs rejected credentials (401). Replace your token in Discogger > Account.") {}
};

class http_401_Search_exception : public http_exception
{
public:
	http_401_Search_exception() : http_exception(401, "Discogs search denied (401). Check your personal token in Discogger > Account.") {}
};

class http_429_exception : public http_exception
{
public:
	http_429_exception() : http_exception(429, "Too Many Requests (429) [Discogs API rate-limit reached.]") {}
};
class Fetcher
{
private:
    // OAUTH_STATE_BEGIN: immutable credentials and dependent object ownership.
    struct oauth_state {
        OAuth::Consumer consumer;
        pfc::string8 token, secret;
        std::unique_ptr<OAuth::Token> access_token;
        std::unique_ptr<OAuth::Client> client;
        oauth_state(const std::string& key, const std::string& consumer_secret,
                    const pfc::string8& value, const pfc::string8& value_secret)
            : consumer(key, consumer_secret), token(value), secret(value_secret) {
            if (token.get_length() || secret.get_length())
                access_token = std::make_unique<OAuth::Token>(token.get_ptr(), secret.get_ptr());
            client = access_token ? std::make_unique<OAuth::Client>(&consumer, access_token.get())
                                  : std::make_unique<OAuth::Client>(&consumer);
        }
    };
    std::mutex m_oauth_mutex;
    std::shared_ptr<oauth_state> m_oauth_state;
    std::shared_ptr<OAuth::Token> request_token;
    std::shared_ptr<const char> m_request_attempt;
    // OAUTH_STATE_END
    std::weak_ptr<oauth_state> search_owner;
    std::shared_ptr<discogger_search::response_store> responses;

	// Guards all rate state after construction; never held over HTTP or sleeps.
	std::mutex m_rate_mutex;
    discogger_net::api_cooldown m_api_cooldown;
	chrono::steady_clock::time_point m_last_fetch;
	double m_fetch_wait_rolling_avg;
	size_t m_ratelimit_max;
	size_t m_ratelimit_remaining;
	size_t m_ratelimit_threshold;
	bool m_ratelimit_cruise;
	double m_throttle_delta;
	size_t m_current_minute;

	http_client::ptr client;
	void fetch_url_impl(const pfc::string8& url, const pfc::string8& params,
        pfc::array_t<t_uint8>& out, abort_callback& p_abort, bool use_oauth,
        const pfc::string8& content_type);

public:
    std::shared_ptr<discogger_search::response_store> search_store() {
        std::lock_guard<std::mutex> lock(m_oauth_mutex);
        if (!responses || search_owner.lock() != m_oauth_state) {
            responses = std::make_shared<discogger_search::response_store>();
            search_owner = m_oauth_state;
        }
        return responses;
    }
    void clear_search_cache() {
        std::lock_guard<std::mutex> lock(m_oauth_mutex);
        responses.reset(); // In-flight sessions cannot repopulate the new cache.
    }
#if defined(DISCOGGER_RUNNER_MEDIA_QA)
    long long runner_test_search_reuse();
private:
    int fixture_requests = -1;
    int fixture_rate_attempts = -1;
public:
#endif
    void fetch_search_html(const pfc::string8& url, const pfc::string8& params,
                           pfc::string8& html, abort_callback& abort);
	Fetcher() {
		m_last_fetch = chrono::steady_clock::now();
		m_fetch_wait_rolling_avg = 1;
		m_ratelimit_max = 60;
		m_ratelimit_threshold = 30;
		m_ratelimit_remaining = 60;
		m_ratelimit_cruise = false;
		m_throttle_delta = 0.0;

		time_t currentTime;
		struct tm* localTime;

		time(&currentTime);
		localTime = localtime(&currentTime);

		m_current_minute = localTime->tm_min;

		int n = 0;
		while (!service_enum_t<http_client>().first(client)) {
			log_msg("Waiting a little for http_client...");
			Sleep(200);
			if (++n == 19) {
				foo_discogs_exception ex("Timed out waiting for http_client.");
				throw ex;
			}
		}
		log_msg("http_client service ready");
	}

	~Fetcher() = default;

	void fetch_html(const pfc::string8 &url,
				const pfc::string8 &params,
				pfc::string8 &html,
				abort_callback &p_abort,
				bool use_oauth = true);

	void fetch_url(const pfc::string8 &url,
				const pfc::string8 &params,
				pfc::array_t<t_uint8> & out,
				abort_callback &p_abort,
				bool use_oauth = true,
				const pfc::string8 &content_type = "application/xml,text/html,image/jpeg");

	void fetch_html_simple_log(const pfc::string8& url,
		const pfc::string8& params,
		pfc::string8& out,
		abort_callback& p_abort,
		bool throw_abort = true,
		const pfc::string8& content_type = "application/xml,text/html" /*, image / jpeg"*/);

	// OAuth stuff
	void set_oauth(const pfc::string8 &token, const pfc::string8 &token_secret);
	void init_oauth();
	void update_oauth(const pfc::string8 &token, const pfc::string8 &token_secret);
	void test_oauth(const pfc::string8 &token, const pfc::string8 &token_secret, abort_callback &p_abort);
	pfc::string8 oauth_sign_url_header(const pfc::string8& url, const pfc::string8& params);
	pfc::string8 get_oauth_authorize_url(abort_callback &p_abort);
	OAuth::Token * generate_oauth(pfc::string8 &code, abort_callback &p_abort);
};
