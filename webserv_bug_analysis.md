# Webserv — Peer Review Bug Analysis

---

## Overview

The `TODO.md` contains **6 issues** flagged by a peer. Below is a full breakdown of each one: its root cause, the exact location in the code, how it affects the server's correctness or performance, and the most efficient fix that preserves non-blocking behaviour.

Beyond the TODO items, two additional structural bugs found during analysis are documented at the end.

---

## Bug 1 — Autoindex Output Is Not Sorted

**TODO entry:** `Autoindexing order`

### Location
`src/http/HttpResponseUtils.cpp` → `HttpResponse::_generateAutoindex()`

```cpp
struct dirent* entry;
while ((entry = readdir(dir)) != NULL)
{
    std::string name = entry->d_name;
    html += "<li><a href=\"" + name + ...
}
```

### Root Cause
`readdir()` returns entries in filesystem/inode order, which is essentially arbitrary. No sorting is applied before generating the HTML list.

### How It Affects the Server
Functionally it still works, but during a peer evaluation the evaluator will notice immediately because directory listings look disorganized and differ between runs. Evaluators routinely check this.

### Fix
Collect all entries into a `std::vector<std::string>`, sort alphabetically (with directories first as NGINX does), then render:

```cpp
std::string HttpResponse::_generateAutoindex(const std::string& directoryPath)
{
    DIR* dir = opendir(directoryPath.c_str());
    if (!dir) return "";

    std::vector<std::string> dirs, files;
    struct dirent* entry;
    while ((entry = readdir(dir)) != NULL)
    {
        std::string name = entry->d_name;
        if (name == ".") continue;          // skip "." but keep ".."
        if (entry->d_type == DT_DIR)
            dirs.push_back(name + "/");
        else
            files.push_back(name);
    }
    closedir(dir);
    std::sort(dirs.begin(), dirs.end());
    std::sort(files.begin(), files.end());

    std::string uri = _request.getUri();
    if (uri.empty() || uri[uri.size()-1] != '/') uri += '/';

    std::string html = "<html><body><h1>Index of " + uri + "</h1><hr><ul>";
    for (size_t i = 0; i < dirs.size(); ++i)
        html += "<li><a href=\"" + uri + dirs[i] + "\">" + dirs[i] + "</a></li>";
    for (size_t i = 0; i < files.size(); ++i)
        html += "<li><a href=\"" + uri + files[i] + "\">" + files[i] + "</a></li>";
    html += "</ul><hr></body></html>";
    return html;
}
```

---

## Bug 2 — Hardcoded Index and Error-Page Paths

**TODO entry:** `index files are NOT STATIC, they can be changed by the corrector. DO NOT HARDCODE PATHS.`

### Location
`src/config/Server.cpp` — `Server::Server()` constructor

```cpp
Server::Server()
{
    ...
    index.push_back("index.html");           // <-- hardcoded
    errorPage = "errorPages/default.html";   // <-- hardcoded
}
```

### Root Cause
The constructor pushes `"index.html"` as a default index filename and hardcodes the error-page path. During evaluation, the evaluator is expected to modify the config file to point to different filenames. If the config does declare an `index` directive, `parsIndex()` calls `index.clear()` before filling new values, so that case is handled. However the default fallback that activates when the config contains **no** `index` directive at all is permanently `index.html`. The error page default path is also hardcoded and may not match the evaluator's filesystem layout.

### How It Affects the Server
If an evaluator removes or renames the `index.html` directive from the config, the server silently falls back to trying to open `index.html` which may not exist, resulting in either a 404 or a 403 instead of the proper directory listing or configured default.

### Fix
Remove the hardcoded default from the constructor. Let `handleGet()` handle the "no index found" case by falling through to autoindex or 403 naturally. Also make the error-page lookup relative to `root` only at lookup time, not at construction time:

```cpp
Server::Server()
{
    port = 8000;
    host = "127.0.0.1";
    root = ".";
    serverName = "webServer";
    max_body = 1048576;
    // Do NOT push any default index here.
    // Do NOT set a hardcoded errorPage path here.
    errorPage = "";   // empty = use built-in inline error page
}
```

Then in `handleGet()`, if `indices` is empty, fall directly to the autoindex/403 branch.

---

## Bug 3 — Postman (and Browsers) Cannot Upload Images via POST

**TODO entry:** `Postman cannot send a picture via POST request.`

### Location
`src/http/HttpResponse.cpp` — `HttpResponse::handlePost()` — body-size check placement

```cpp
void HttpResponse::handlePost()
{
    // ... CGI check first ...
    if (_location != NULL && !_location->getcgipass().empty()) {
        ...
        _runCgi(cgi, true);
        return;
    }

    // Body size check comes AFTER CGI, but should come FIRST:
    if (_request.getBody().length() > _server.getmaxBody())
    {
        _statusCode = 413;
        return;
    }
    ...
    std::string uploadDir;
    if (_location != NULL && !_location->getuploadstore().empty())
        uploadDir = _location->getuploadstore();
    else
        uploadDir = "./www/uploads";       // <-- second hardcoded path
    ...
}
```

Also in `src/server/clientWrite.cpp` — `sendBodyChunk()`:

```cpp
void sendBodyChunk(std::map<int, ClientInfo>& map, int fd, ClientInfo &client)
{
    size_t offset = client.resp_read - client.headers.length();
    std::ifstream file(client.body_path.c_str(), std::ios::in | std::ios::binary);
    // File is opened FROM SCRATCH on every single EPOLLOUT event
    file.seekg(offset);
    ...
}
```

### Root Cause — Three independent sub-problems

**3a. Body-size check after CGI check.**
A large image upload arrives. The CGI block runs first. If the location has no cgi_pass defined, execution falls through to the size check. But the max_body default is 1 MB. An image from Postman is often 2–5 MB. The check returns 413, the upload fails. The fix is to move the max_body check to the very top of `handlePost()`, before anything else.

**3b. Hardcoded upload directory fallback.**
`uploadDir = "./www/uploads"` is a relative path that is resolved relative to wherever the binary was launched from, not relative to the configured `root`. On the evaluator's machine this directory likely does not exist, so `ofstream` fails to open and the server returns 500.

**3c. File re-opened on every `EPOLLOUT` event in `sendBodyChunk`.**
For a 1.4 MB image (like `said.jpg` in the project), the file is sent in 8192-byte chunks. That is ~175 `EPOLLOUT` events. Each event opens the file, seeks to the current offset, reads 8 KB, closes it again — **175 open/seek/read/close cycles for one image**. Under `siege` this multiplies badly. This is the performance bug that makes parallel image transfers slow or time out.

### Fixes

**3a — Move size check first:**
```cpp
void HttpResponse::handlePost()
{
    // Check body size FIRST, regardless of CGI or upload
    if (_request.getBody().length() > _server.getmaxBody())
    {
        _statusCode = 413;
        return;
    }
    // ... rest of method ...
}
```

**3b — Use configured root for the upload fallback:**
```cpp
std::string uploadDir;
if (_location != NULL && !_location->getuploadstore().empty())
    uploadDir = _location->getuploadstore();
else
    uploadDir = _server.getroot() + "/uploads";  // relative to configured root
```

**3c — Cache the open file descriptor in `ClientInfo`:**
Add an `std::ifstream* body_file` pointer (or a file descriptor + `pread`) to `ClientInfo`. Open the file once in `setMapResponse` and close it in `closeClient`. Then `sendBodyChunk` just calls `file.read()` on the already-open, already-positioned stream:

```cpp
// In ClientInfo:
std::ifstream* body_file;  // opened once, closed in closeClient

// In setMapResponse, after building response:
if (!map[fd].body_path.empty()) {
    map[fd].body_file = new std::ifstream(map[fd].body_path.c_str(),
                                          std::ios::in | std::ios::binary);
}

// In sendBodyChunk:
void sendBodyChunk(std::map<int, ClientInfo>& map, int fd, ClientInfo& client)
{
    if (!client.body_file || !client.body_file->is_open()) {
        closeClient(fd, map); return;
    }
    char buffer[8192];
    client.body_file->read(buffer, sizeof(buffer));
    std::streamsize b_send = client.body_file->gcount();
    if (b_send > 0) {
        ssize_t b_sent = send(fd, buffer, b_send, MSG_NOSIGNAL);
        if (b_sent > 0) { client.resp_read += b_sent; client.cltime = time(0); }
        else if (b_sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
            closeClient(fd, map);
    } else {
        closeClient(fd, map);   // EOF reached, transfer complete
    }
}
```

---

## Bug 4 — Location Path Prefix Appended to Root (Wrong File Resolution)

**TODO entry:** `Location argument MUST NOT BE APPENDED TO THE ACTUAL PATH. Location argument is the concern of the client. File paths are "root" instruction parameter and location param should NOT be appended to it.`

### Location
`src/http/HttpResponseParser.cpp` → `HttpResponse::_buildFullPath()`

```cpp
std::string HttpResponse::_buildFullPath()
{
    std::string root;
    if (_location != NULL && !_location->getroot().empty())
        root = _location->getroot();
    else
        root = _server.getroot();
    fullPath = root + _request.getPath();   // <-- BUG
    return fullPath;
}
```

### Root Cause
The subject specifies (Chapter IV.3): *"if URL `/kapouet` is rooted to `/tmp/www`, URL `/kapouet/pouic/toto/pouet` will search for `/tmp/www/pouic/toto/pouet`."*

The location path (`/kapouet`) is the **URL prefix** the client uses. It must be **stripped** from the request path before appending to the root. The current code does `root + request.getPath()` which for the example above produces `/tmp/www/kapouet/pouic/toto/pouet` — an extra `/kapouet` level that does not exist on disk.

### How It Affects the Server
Every static file request to any configured location other than `/` returns 404, because the path constructed never matches the real filesystem layout. This is one of the most critical functional bugs.

### Fix

```cpp
std::string HttpResponse::_buildFullPath()
{
    std::string root;
    std::string locPath;

    if (_location != NULL && !_location->getroot().empty())
        root = _location->getroot();
    else
        root = _server.getroot();

    if (_location != NULL)
        locPath = _location->getpath();   // e.g. "/kapouet"

    std::string reqPath = _request.getPath();   // e.g. "/kapouet/pouic/toto/pouet"

    // Strip the location prefix from the request path
    if (!locPath.empty() && locPath != "/" &&
        reqPath.compare(0, locPath.size(), locPath) == 0)
    {
        reqPath = reqPath.substr(locPath.size());  // -> "/pouic/toto/pouet"
        if (reqPath.empty()) reqPath = "/";
    }

    return root + reqPath;   // -> "/tmp/www/pouic/toto/pouet"
}
```

---

## Bug 5 — Autoindex Links Resolve to Wrong URL

**TODO entry:** `Fix autoindex links, file name must be appended to CURRENT root, not LOCATION ROOT.`

### Location
`src/http/HttpResponseUtils.cpp` → `HttpResponse::_generateAutoindex()`

```cpp
html += "<li><a href=\"" + name + (entry->d_type == DT_DIR ? "/" : "") + "\">" + name + "</a></li>";
```

### Root Cause
The `href` is just the bare filename (e.g., `file.txt`). Browsers resolve relative hrefs against the **current page URL**. If the user visits `/kapouet` (no trailing slash) and the response is an autoindex page, the browser base URL is `/kapouet`. Clicking the relative link `file.txt` resolves to `/file.txt`, not `/kapouet/file.txt`. Even with a trailing slash, after Bug 4 is fixed, the root mapping means the relative href is still ambiguous.

The correct approach is to prefix each link with the **request URI** so every link is absolute-path-style and unambiguous regardless of trailing slash or location mapping.

### Fix
This is already shown in the Bug 1 fix above. The key change is:

```cpp
// Build absolute hrefs using the request URI as the base
std::string uri = _request.getUri();
if (uri.empty() || uri[uri.size()-1] != '/') uri += '/';
// then:
html += "<li><a href=\"" + uri + name + "\">" + name + "</a></li>";
```

For a request URI of `/kapouet/`, a file named `pouet.html` gets href `/kapouet/pouet.html` — always correct regardless of how the location is configured.

---

## Bug 6 — Duplicate Locations Are Silently Ignored Instead of Rejected

**TODO entry:** `*** PARSING *** Handle duplicate Locations (NOT ALLOWED).`

### Location
`src/config/Location.cpp` → `Location::parsPath()`  
`src/config/Server.cpp` → `Server::parsLocation()`

```cpp
// Location.cpp
bool Location::parsPath(std::vector<std::string> &token, size_t &i, Server& server)
{
    bool result = true;
    ...
    for(size_t j = 0; j < locations.size(); j++)
    {
        if(locations[j].getpath() == locationPath)
        {
            result = false;   // <-- silently sets flag, no error thrown
            break;
        }
    }
    path = token[i];   // path is set even for duplicates
    ...
    return result;
}

// Server.cpp
void Server::parsLocation(...)
{
    Location loc;
    bool isValid = loc.parsPath(token, i, *this);
    while (i < token.size() && token[i] != "}")
    {
        // parses the entire duplicate location block anyway
    }
    ...
    if (isValid)              // <-- duplicate is parsed but silently dropped
        location.push_back(loc);
}
```

### Root Cause
When a duplicate location path is detected, `parsPath` sets `result = false` and parsing continues normally — the duplicate block is fully tokenized and then discarded at the end. No exception is raised, no warning is logged. The config file is silently malformed.

### How It Affects the Server
A malformed config with two `location /upload { ... }` blocks should refuse to start. Instead the server starts with only the first definition active, and the operator has no indication that the second block was ignored. During evaluation, the evaluator may deliberately place duplicate blocks to test parser robustness and will expect a clear error.

### Fix
Throw a `std::runtime_error` as soon as the duplicate is detected, before parsing the block body:

```cpp
bool Location::parsPath(std::vector<std::string> &token, size_t &i, Server& server)
{
    i++;
    if (i >= token.size())
        throw std::runtime_error("Expected path value");
    std::string locationPath = token[i];
    if (locationPath[0] != '/')
        throw std::runtime_error("Location path must start with '/'");

    std::vector<Location>& locations = server.getlocation();
    for(size_t j = 0; j < locations.size(); j++)
    {
        if(locations[j].getpath() == locationPath)
            throw std::runtime_error("Duplicate location: " + locationPath);  // FAIL HARD
    }

    path = token[i];
    i++;
    if (i >= token.size() || token[i] != "{")
        throw std::runtime_error("Expected '{' after location path");
    i++;
    return true;   // always true now; exception handles the bad case
}
```

---

## Additional Bug A — epoll_wait Event Buffer Too Small for Siege Load Testing

**TODO entry:** `Use siege to test polling.`

### Location
`src/server/startConnection.cpp` → `startConnection()`

```cpp
struct epoll_event events[12];   // only 12 events processed per wake-up
waitepoll = epoll_wait(fdepoll, events, 12, 5000);
```

### Root Cause
The event array is fixed at 12 slots. Under `siege` (which opens hundreds of concurrent connections), `epoll_wait` wakes up but can only hand 12 fds at a time to the loop. The remaining ready fds have to wait for the next `epoll_wait` iteration. Because `checkTimeouts()` is called at the end of every iteration — including iterations where the wait returned immediately with 12 events — slow clients are at risk of being timed out prematurely while legitimate traffic is queued.

### Fix
Increase the array size to a value that matches expected concurrency, and add a loop that keeps calling `epoll_wait` with zero timeout as long as events are being returned:

```cpp
const int MAX_EVENTS = 256;
struct epoll_event events[MAX_EVENTS];
waitepoll = epoll_wait(fdepoll, events, MAX_EVENTS, 5000);
```

---

## Additional Bug B — File Re-Opened on Every Write Event (Covered in Bug 3c)

Already documented under Bug 3c. The core impact is that serving any file larger than 8 KB causes repeated `open()`/`lseek()`/`close()` syscalls, one per `EPOLLOUT` event. Under `siege` with many concurrent downloads this saturates the file descriptor table and produces noticeable latency. Fix: open the file once, store the stream in `ClientInfo`, close it in `closeClient`.

---

## Summary Table

| # | TODO Item | File | Function | Severity |
|---|-----------|------|----------|----------|
| 1 | Autoindex order | `HttpResponseUtils.cpp` | `_generateAutoindex` | Low |
| 2 | Hardcoded index/error paths | `Server.cpp` | `Server()` constructor | Medium |
| 3a | POST body-size check after CGI | `HttpResponse.cpp` | `handlePost` | High |
| 3b | Hardcoded upload dir fallback | `HttpResponse.cpp` | `handlePost` | High |
| 3c | File re-opened per write event | `clientWrite.cpp` | `sendBodyChunk` | High |
| 4 | Location prefix not stripped from path | `HttpResponseParser.cpp` | `_buildFullPath` | **Critical** |
| 5 | Autoindex hrefs use bare filename | `HttpResponseUtils.cpp` | `_generateAutoindex` | High |
| 6 | Duplicate locations silently dropped | `Location.cpp` / `Server.cpp` | `parsPath` / `parsLocation` | Medium |
| A | epoll event array too small | `startConnection.cpp` | `startConnection` | Medium |
