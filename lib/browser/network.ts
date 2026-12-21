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

/** One IPv4 adapter in provider enumeration order. The network provider
 * chooses which interfaces and hardware addresses may be seen by the guest. */
export interface NetworkAdapter {
  name: string;
  description: string;
  index: number;
  type: number;
  /** Windows IF_OPER_STATUS. Omitted means unknown (4). Up (1) exposes a
   * non-loopback interface as an active guest network through Winsock NLA. */
  operStatus?: 1 | 2 | 3 | 4 | 5 | 6 | 7;
  physicalAddress: Uint8Array;
  addresses: readonly { ip: string; mask: string }[];
  gateway?: string;
  dhcpEnabled?: boolean;
  dhcpServer?: string;
}

/** Host networking adapter for 32-bit and 64-bit Winsock. */
export interface ExecuteNetwork {
  /** Optional. Winsock connectivity alone does not expose host interfaces. */
  getAdaptersInfo?(signal: AbortSignal): Promise<readonly NetworkAdapter[]>;
  /** Resolve using the backend's resolver, optionally restricted by IP family. */
  resolve(host: string, options: { family?: NetworkFamily; signal: AbortSignal }): Promise<string[]>;
  /** Dial a numeric peer. Aborting the signal closes the connection. */
  connectTcp(peer: NetworkEndpoint, signal: AbortSignal): Promise<TcpConnection>;
  /** Open an ephemeral UDP socket. Aborting the signal closes it. */
  openUdp(family: NetworkFamily, signal: AbortSignal): Promise<UdpSocket>;
}
