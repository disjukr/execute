export type NetworkFamily = 4 | 6;

export interface NetworkEndpoint {
  /** A numeric IP, not a DNS name. IPv6 may carry a numeric zone suffix when supported. */
  ip: string;
  port: number;
}

export interface TcpConnection {
  /** Peer EOF ends this stream without closing the write side. */
  readonly readable: ReadableStream<Uint8Array>;
  /** Closing the writer sends FIN without closing the read side. */
  readonly writable: WritableStream<Uint8Array>;
  /** Close both directions. Safe to call more than once. */
  close(): void;
}

export interface UdpDatagram {
  from: NetworkEndpoint;
  bytes: Uint8Array;
}

export interface UdpSocket {
  readonly readable: ReadableStream<UdpDatagram>;
  /** Maximum outbound datagram size in bytes, if known. */
  readonly maxPayload?: number;
  /** Reject oversize datagrams. Success is not a delivery acknowledgement. */
  send(to: NetworkEndpoint, bytes: Uint8Array): Promise<void>;
  /** Release the socket. Safe to call more than once. */
  close(): void;
}

/** Host networking adapter for a future Winsock implementation. */
export interface ExecuteNetwork {
  /** Resolve using the backend's resolver, optionally restricted by IP family. */
  resolve(host: string, options: { family?: NetworkFamily; signal: AbortSignal }): Promise<string[]>;
  /** Dial a numeric peer. Aborting the signal closes the connection. */
  connectTcp(peer: NetworkEndpoint, signal: AbortSignal): Promise<TcpConnection>;
  /** Open an ephemeral UDP socket. Aborting the signal closes it. */
  openUdp(family: NetworkFamily, signal: AbortSignal): Promise<UdpSocket>;
}
