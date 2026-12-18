# two faults of ixwebsocket 11.4.5 that break connections when more is sent than the network
# takes at once (the full-resolution view does that all the time). applied to the downloaded
# source when configuring; doing it twice changes nothing
#
#  1. after a blocked write, mbedtls must be called again with the same length. the library
#     called it with everything queued since, and mbedtls then reports bytes as sent that were
#     not: the other side gets a damaged stream
#  2. what was still unsent when a connection broke was sent first on the next connection,
#     ahead of the handshake, so signing in again failed until it was used up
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
