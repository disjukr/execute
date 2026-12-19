// SPDX-License-Identifier: GPL-2.0-or-later
// The private Chrome fixture serves one MP4 track or separate WebM video
// and audio from memory. Only the test page and its own tracks exist.
export type StreamFixture = { player: Uint8Array; tracks: Uint8Array[] };

const encoder = new TextEncoder();
const empty = new Uint8Array();

export function streamResponse(request: string, {player,tracks}: StreamFixture) {
  const path = /^GET (\/[^ ]*) HTTP\/1\.[01]\r\n/.exec(request)?.[1];
  function reply(status: string, type: string, body: Uint8Array=empty, range?: string) {
    const header=encoder.encode([
      "HTTP/1.1 "+status, "Content-Type: "+type, "Content-Length: "+body.length,
      ...(range ? ["Accept-Ranges: bytes","Content-Range: bytes "+range] : []),
      "Cache-Control: no-store", "Connection: close", "", "",
    ].join("\r\n"));
    return {path:range && body.length ? path+" bytes "+range : path, header, body};
  }
  if (path==="/player") return reply("200 OK","text/html; charset=utf-8",player);
  const index=path==="/track/0" ? 0 : path==="/track/1" ? 1 : -1;
  const track=tracks[index];
  if (!track) return reply("404 Not Found","text/plain");
  // The player asks for a single explicit and bounded byte range per
  // append. An accidental full download must fail this test.
  const fields=[...request.matchAll(/\r\nrange:([^\r\n]*)/gi)];
  const range=fields.length===1 && /^\s*bytes=(\d+)-(\d+)\s*$/i.exec(fields[0][1]);
  const first=range ? Number(range[1]) : -1,last=range ? Number(range[2]) : -1;
  if (first<0 || last<first || last>=track.length || last-first>=262144)
    return reply("416 Range Not Satisfiable","text/plain",empty,"*/"+track.length);
  const type=tracks.length===1 ? "video/mp4" : index===0 ? "video/webm" : "audio/webm";
  return reply("206 Partial Content",type,track.subarray(first,last+1),first+"-"+last+"/"+track.length);
}
