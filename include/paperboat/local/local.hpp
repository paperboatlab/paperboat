// Whose a connection within this computer is (paperboat::local), for a server on 127.0.0.1 that answers the programs of
// the user it runs as.
//
//   // in the server's handler, before anything of the request is done
//   const std::string no = paperboat::local::refusal("Articula", peer_ip, peer_port, "127.0.0.1", port);
//   if (!no.empty()) return respond(403, "text/plain", no);
//
// It is what the kit's app-server.js has for the servers in Node (`ownUserOnly`). It needs nothing else of paperboat.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace paperboat::local {

// Whether a program of this program's own user, or of root's, has the client's end of the connection from
// `client`:`client_port` to the server at `server`:`server_port`, both 127.0.0.1 or ::1. The system says it: Linux in
// /proc/net/tcp, macOS in the open files of each process, which it shows of root's programs only to root. False when no
// program has it any more. Throws std::runtime_error, with why, when the system gives no answer. Any thread may ask.
// `also`: one more user whose programs count as its own, by number. macOS says it of another user only to root.
bool own_connection(const std::string& client, std::uint16_t client_port, const std::string& server,
                    std::uint16_t server_port, std::optional<std::uint32_t> also = std::nullopt);

// The sentence the server of `app` answers another's connection with (403), or one the system says nothing about; empty
// for one of its own. The reason goes to std::cerr, each once. Not on Windows, where it is always empty.
std::string refusal(const std::string& app, const std::string& client, std::uint16_t client_port, const std::string& server,
                    std::uint16_t server_port, std::optional<std::uint32_t> also = std::nullopt);

}  // namespace paperboat::local
