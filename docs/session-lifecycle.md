# RDP session lifecycle

A connection authenticates before negotiating H.264 graphics. With NLA/CredSSP,
FreeRDP verifies the configured RDP credentials before Client Info. The retained
authenticated state also permits clients that omit the Client Info password.
Explicit TLS connections authenticate when Client Info reaches PostConnect.

Start the 15-second H.264 negotiation timeout in PostConnect after successful
authentication. Do not measure it from TCP accept: mstsc can establish a
connection before the user finishes a credentials prompt. Time spent entering
credentials must not consume the graphics negotiation budget. FreeRDP continues
to manage transport and authentication failures.

After activation, open the dynamic graphics channel and require AVC420/H.264
capabilities before starting a Core media subscription. Reject unsupported
clients and retain the bounded graphics negotiation timeout for clients that
fail to complete graphics setup after authentication.

For regression verification, delay a real client's NLA token by more than 15
seconds after TCP/TLS connection, then authenticate successfully. Require H.264
negotiation and a decoded image. Also verify incorrect credentials are rejected,
NLA accepts omitted Client Info passwords, TLS clients still connect, and clients
without H.264 capabilities are rejected.
