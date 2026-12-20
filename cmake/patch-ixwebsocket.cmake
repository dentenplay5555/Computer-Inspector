# changes to ixwebsocket 11.4.5. 5 and 6 are faults too; 1 and 2 are faults that break connections when more is sent
# than the network takes at once (the full-resolution view does that all the time); 3 and 4
# make video arrive evenly. applied to the downloaded source when configuring; doing it twice
# changes nothing
#
#  1. after a blocked write, mbedtls must be called again with the same length. the library
#     called it with everything queued since, and mbedtls then reports bytes as sent that were
#     not: the other side gets a damaged stream
#  2. what was still unsent when a connection broke was sent first on the next connection,
#     ahead of the handshake, so signing in again failed until it was used up
#  3. the server left nagle's algorithm on: the end of every message could wait for the other
#     side's next acknowledgement, tens of ms. the client side had it off already
#  4. sending moved the whole unsent rest to the front after every 16 kb
#  5. when the other side was gone without a goodbye (browser crashed, pc switched off), the
#     error code was still "try again" from the read before. the connection was then never
#     closed, and its thread tried again without a pause: one processor core for each
#  6. on windows it never asked to be told that the other side closed: the same, without the load
function(ix_patch file from to)
  file(READ "${file}" s)
  string(FIND "${s}" "${to}" done)
  if(NOT done EQUAL -1)
    return()
  endif()
  string(FIND "${s}" "${from}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "cmake/patch-ixwebsocket.cmake no longer fits ${file}")
  endif()
  string(REPLACE "${from}" "${to}" s "${s}")
  file(WRITE "${file}" "${s}")
endfunction()

ix_patch("${IX_DIR}/IXSocketMbedTLS.h"
"        std::mutex _mutex;"
"        std::mutex _mutex;
        size_t _blockedWrite = 0; // patched: length of the write to repeat")
ix_patch("${IX_DIR}/IXSocketMbedTLS.cpp"
"        ssize_t res = mbedtls_ssl_write(&_ssl, (unsigned char*) buf, nbyte);
"
"        if (_blockedWrite > 0 && nbyte > _blockedWrite) nbyte = _blockedWrite; // patched
        ssize_t res = mbedtls_ssl_write(&_ssl, (unsigned char*) buf, nbyte);
        _blockedWrite =
            (res == MBEDTLS_ERR_SSL_WANT_READ || res == MBEDTLS_ERR_SSL_WANT_WRITE) ? nbyte : 0;
")
ix_patch("${IX_DIR}/IXWebSocketTransport.cpp"
"                                                         int timeoutSecs)
    {
        std::lock_guard<std::mutex> lock(_socketMutex);
"
"                                                         int timeoutSecs)
    {
        { // patched: nothing of the last connection may reach this one
            std::lock_guard<std::mutex> lock(_txbufMutex);
            _txbuf.clear();
        }
        _rxbuf.clear();
        _chunks.clear();
        std::lock_guard<std::mutex> lock(_socketMutex);
")
ix_patch("${IX_DIR}/IXSocketServer.cpp"
"            if (getConnectedClientsCount() >= _maxConnections)
"
"            { // patched: send small messages at once
                int flag = 1;
                setsockopt(clientFd, IPPROTO_TCP, TCP_NODELAY, (char*) &flag, sizeof(flag));
            }
            if (getConnectedClientsCount() >= _maxConnections)
")
ix_patch("${IX_DIR}/IXSocketServer.cpp"
"#include <stdio.h>
"
"#include <stdio.h>
#ifndef _WIN32 // patched: TCP_NODELAY
#include <netinet/in.h>
#include <netinet/tcp.h>
#endif
")
ix_patch("${IX_DIR}/IXWebSocketTransport.cpp"
"        while (_txbuf.size())
        {
            ssize_t ret = 0;
            {
                std::lock_guard<std::mutex> lock(_socketMutex);
                ret = _socket->send((char*) &_txbuf[0], _txbuf.size());
            }
"
"        size_t sent = 0; // patched: what was sent is removed once, at the end
        struct Trim
        {
            std::vector<uint8_t>& buf;
            size_t& n;
            ~Trim() { buf.erase(buf.begin(), buf.begin() + n); }
        } trim {_txbuf, sent};
        while (sent < _txbuf.size())
        {
            ssize_t ret = 0;
            {
                std::lock_guard<std::mutex> lock(_socketMutex);
                ret = _socket->send((char*) &_txbuf[sent], _txbuf.size() - sent);
            }
")
ix_patch("${IX_DIR}/IXWebSocketTransport.cpp"
"                _txbuf.erase(_txbuf.begin(), _txbuf.begin() + ret);
"
"                sent += (size_t) ret; // patched
")
ix_patch("${IX_DIR}/IXSocketMbedTLS.cpp"
"                errno = EWOULDBLOCK;
            }
            return -1;
"
"                errno = EWOULDBLOCK;
                return -1;
            }
            // patched: not the code of an earlier call
#ifdef _WIN32
            WSASetLastError(WSAECONNRESET);
#else
            errno = ECONNRESET;
#endif
            return -1;
")
ix_patch("${IX_DIR}/IXSocketMbedTLS.cpp"
"        else
        {
            return -1;
        }
    }

    ssize_t SocketMbedTLS::recv("
"        else
        {
            // patched: as in recv
#ifdef _WIN32
            WSASetLastError(WSAECONNRESET);
#else
            errno = ECONNRESET;
#endif
            return -1;
        }
    }

    ssize_t SocketMbedTLS::recv(")
ix_patch("${IX_DIR}/IXNetSystem.cpp"
"networkEvents |= FD_READ  | FD_ACCEPT;"
"networkEvents |= FD_READ | FD_ACCEPT | FD_CLOSE; // patched")
ix_patch("${IX_DIR}/IXNetSystem.cpp"
"(FD_READ  | FD_ACCEPT | FD_OOB)) fd->revents"
"(FD_READ | FD_ACCEPT | FD_OOB | FD_CLOSE)) fd->revents")
