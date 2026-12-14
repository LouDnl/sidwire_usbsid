// Small blocking GETs and PUTs against the C64U's REST API (no JUCE in the core): device info, configs, and
// changing a config value.
#pragma once

#include <string>

namespace msid {

/// GET path from host:port, with X-Password when set, 2 s timeouts. Returns the HTTP status
/// (0 = no answer) and fills body.
int httpGet (const std::string& host, int port, const std::string& password, const std::string& path,
             std::string& body);

/// PUT path (no body), as httpGet. The C64U changes a setting with
/// PUT /v1/configs/<category>/<item>?value=<value>.
int httpPut (const std::string& host, int port, const std::string& password, const std::string& path,
             std::string& body);

/// Percent-encodes everything but letters, digits and -_.~ (for a path segment or a query value).
std::string urlEncode (const std::string&);

/// The string value of "key" in a flat JSON body ("" if absent). Enough for the C64U's replies.
std::string jsonString (const std::string& body, const std::string& key);

} // namespace msid
