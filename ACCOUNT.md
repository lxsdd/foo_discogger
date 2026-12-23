# Connecting Discogger to Discogs

In foobar2000 Preferences, select Discogger and open Account. Click Open Discogs settings, sign in and copy your personal access token from Developers. Paste only the token into the masked field. Click Test to check your Discogs identity, then Apply. The test uses the same authenticated HTTPS path as search and does not change your saved login.

The Windows user who saved the token can reuse it after restart. A copied portable profile may require a new login. A blank field preserves saved credentials. Applying a replacement supersedes legacy OAuth settings. Remove saved credentials and Apply to sign out locally. Revoke compromised tokens on Discogs. Never post credentials or include them in reports.

If Discogs returns 401, verify the personal token and replace it if revoked. Check connectivity before rotating credentials on a timeout. No application key, app secret or PIN is required.

Repeated searches can reuse successful responses for five minutes with the memory cache enabled. Hold Shift when starting a search to refresh.
