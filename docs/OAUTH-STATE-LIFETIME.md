# OAuth state lifetime and stale exchange safety

The shared Fetcher previously deleted its OAuth client/access token while worker
threads could still sign with them. Repeated `set_oauth` leaked the old consumer;
a client-construction failure in `update_oauth` left the live client null and its
stored token strings changed, preventing a simple same-value retry from repairing
it. These are source-level ownership defects, independent of live credentials.

Credentials and their dependent Consumer/Token/Client now live in one RAII state.
The Client is destroyed before its Token and Consumer. A complete replacement is
constructed before publishing its shared pointer; allocation failure retains the
previous usable state. A short mutex serializes configuration, client construction
and signing. It also covers the independent identity-test signer. No HTTP call,
body parsing, UI action or network wait occurs under this mutex. Existing injected
runner credentials remain process-only and use the unchanged all-or-none GitHub
Actions check; production placeholders/configuration and component identity stay
unchanged.

Request-token acquisition retains the credential state and a unique attempt
identity across HTTP. A newer acquisition or credential replacement invalidates
its older response. Access-token exchange retains the request-token/state pair,
uses a local PIN-bearing Token instead of mutating the shared request Token, and
rejects a response if either retained identity changed. Abort checks precede HTTP
and publication. A no-op configuration update preserves the active PIN exchange.
These checks end at method publication: they do not prove a remote transaction was
rolled back, invalidate a token already issued remotely, or cancel host/UI work
after the method returns. Concurrent exchanges using the same still-current request
Token remain subject to the provider's one-use-token policy.

`tests/fetch_oauth_original_test.py` extracts the production state definition and
all seven original OAuth method definitions verbatim, then compiles them against
synthetic OAuth and HTTP boundaries. It executes 23 cases in the production variant
and 27 in the runner-QA variant, including serialized concurrent signing/update,
allocation failure preservation, repeated setup/destruction, no-op update, early/
late abort, stale configuration/new-request responses and reentrant completion.
The QA variant additionally executes missing/unauthorized credential rejection,
complete synthetic injection and consumer retention on update. Environment inputs
are scrubbed; no actual secrets or network are used. The existing native unit
script compiles and executes both variants in each actual MSVC x86/x64 environment.
The full DLL build verifies compatibility with the pinned real liboauthcpp header.

The exact preceding original fails three independently selected reproductions:
`--case allocation` loses its client, `--case replacement` leaks a consumer, and
`--case signing` allows update/destruction while original signing is held in the
library mock. Mock behavior is not a real OAuth handshake or protected acceptance.
Native DLL/host/GUI/clean non-QA/package/upgrade gates must qualify each new SHA;
protected OAuth execution remains a separate approved-main operation.
