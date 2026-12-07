//! Wire protocol for Goodix 52xd-family fingerprint sensors (USB `27c6:521d`,
//! firmware `GFUSB_GM168SEC_APP_*`), the foundation of the newos fingerprint
//! driver.
//!
//! This crate is pure, dependency-free, and `unsafe`-free: it only encodes and
//! decodes the sensor's byte protocol. The USB transport, the TLS-PSK channel
//! (opened with the device key recovered in `docs/fingerprint-key-recovery.md`),
//! and image capture live in the driver layer on top; the hardware bring-up for
//! those happens on the laptop.
//!
//! Every encoder below is checked in tests against **real bytes captured from
//! the target sensor** (see `docs/fingerprint.md`), so the framing is known
//! correct before any hardware is involved.
//!
//! ## Frame format
//!
//! A full message is an inner *command* wrapped in an outer *packet*:
//!
//! ```text
//! packet: A0 | len16(LE) | hdrsum | <command bytes>
//!         hdrsum = (A0 + len_lo + len_hi) & 0xFF
//! command: cmd | mlen16(LE) | payload... | sum
//!         mlen = payload.len() + 1
//!         sum  = (0xAA - Σ(cmd..payload)) & 0xFF
//! ```
#![forbid(unsafe_code)]
#![warn(missing_docs)]

/// Outer packet flag for a protocol message.
pub const FLAGS_MESSAGE: u8 = 0xA0;

/// Command bytes used by this sensor family (the subset the driver exercises).
pub mod cmd {
    /// Reset the MCU.
    pub const RESET: u8 = 0xA2;
    /// Read the one-time-programmable factory area.
    pub const READ_OTP: u8 = 0xA6;
    /// Read the firmware version string.
    pub const FIRMWARE_VERSION: u8 = 0xA8;
    /// Acknowledgement frame the sensor sends before a command's reply.
    pub const ACK: u8 = 0xB0;
    /// Read the stored pre-shared-key hash (PMK hash). Read-only.
    pub const PRESET_PSK_READ: u8 = 0xE4;
    /// Write/provision the pre-shared key. DESTRUCTIVE — never used by newos
    /// (it would break the device's existing provisioning / Windows Hello).
    pub const PRESET_PSK_WRITE: u8 = 0xE0;
}

/// The flags value used for the PSK-hash read, as seen on the wire.
pub const PSK_READ_FLAGS: u32 = 0xBB02_0001;

/// A protocol decode error. Encoding never fails.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum ProtoError {
    /// Buffer too short for the structure being read.
    TooShort,
    /// Outer header checksum did not match.
    BadHeaderChecksum,
    /// Command body checksum did not match.
    BadBodyChecksum,
    /// Declared length did not fit the buffer.
    BadLength,
}

impl core::fmt::Display for ProtoError {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        let s = match self {
            ProtoError::TooShort => "buffer too short",
            ProtoError::BadHeaderChecksum => "bad header checksum",
            ProtoError::BadBodyChecksum => "bad body checksum",
            ProtoError::BadLength => "declared length does not fit buffer",
        };
        f.write_str(s)
    }
}

impl std::error::Error for ProtoError {}

fn sum8(bytes: &[u8]) -> u8 {
    (bytes.iter().map(|&b| b as u32).sum::<u32>() & 0xFF) as u8
}

/// Wrap command bytes in the outer packet (`A0 | len | hdrsum | command`).
pub fn pack(flags: u8, command: &[u8]) -> Vec<u8> {
    let len = command.len() as u16;
    let mut v = vec![flags, (len & 0xFF) as u8, (len >> 8) as u8];
    v.push(sum8(&v));
    v.extend_from_slice(command);
    v
}

/// Read the outer packet, returning the inner command slice.
pub fn unpack(packet: &[u8]) -> Result<&[u8], ProtoError> {
    if packet.len() < 4 {
        return Err(ProtoError::TooShort);
    }
    if sum8(&packet[0..3]) != packet[3] {
        return Err(ProtoError::BadHeaderChecksum);
    }
    let len = u16::from_le_bytes([packet[1], packet[2]]) as usize;
    packet.get(4..4 + len).ok_or(ProtoError::BadLength)
}

/// Encode a command (`cmd | mlen | payload | sum`). `checksum=false` emits the
/// sentinel `0x88` the sensor uses for a few unchecked frames.
pub fn encode_command(cmd: u8, payload: &[u8], checksum: bool) -> Vec<u8> {
    let mlen = (payload.len() + 1) as u16;
    let mut v = vec![cmd, (mlen & 0xFF) as u8, (mlen >> 8) as u8];
    v.extend_from_slice(payload);
    let c = if checksum {
        (0xAAu32.wrapping_sub(v.iter().map(|&b| b as u32).sum::<u32>()) & 0xFF) as u8
    } else {
        0x88
    };
    v.push(c);
    v
}

/// A decoded command: its byte and its payload (checksum stripped).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Command {
    /// The command byte.
    pub cmd: u8,
    /// The payload (without the trailing checksum).
    pub payload: Vec<u8>,
}

/// Decode a command slice (as returned by [`unpack`]), verifying its checksum.
pub fn decode_command(command: &[u8]) -> Result<Command, ProtoError> {
    if command.len() < 4 {
        return Err(ProtoError::TooShort);
    }
    let mlen = u16::from_le_bytes([command[1], command[2]]) as usize;
    if mlen == 0 || 3 + mlen > command.len() {
        return Err(ProtoError::BadLength);
    }
    let payload = &command[3..3 + mlen - 1];
    let checksum = command[3 + mlen - 1];
    let expected = (0xAAu32.wrapping_sub(sum8(&command[..3 + mlen - 1]) as u32) & 0xFF) as u8;
    if checksum != expected {
        return Err(ProtoError::BadBodyChecksum);
    }
    Ok(Command {
        cmd: command[0],
        payload: payload.to_vec(),
    })
}

/// Build a full on-the-wire message for a command + payload.
pub fn message(cmd: u8, payload: &[u8]) -> Vec<u8> {
    pack(FLAGS_MESSAGE, &encode_command(cmd, payload, true))
}

/// Decode a full message into its command. Convenience for `unpack` +
/// `decode_command`.
pub fn decode_message(packet: &[u8]) -> Result<Command, ProtoError> {
    decode_command(unpack(packet)?)
}

// ---------------------------------------------------------------- requests

/// Request the firmware version string.
pub fn firmware_version_request() -> Vec<u8> {
    message(cmd::FIRMWARE_VERSION, &[0, 0])
}

/// Request the OTP (factory) block.
pub fn read_otp_request() -> Vec<u8> {
    message(cmd::READ_OTP, &[0, 0])
}

/// Request the stored PSK hash: `len=32, offset=0, flags, 0`, each little-endian
/// `u32`. Read-only — reads the hash, never the key, and writes nothing.
pub fn preset_psk_read_request() -> Vec<u8> {
    let mut payload = Vec::with_capacity(16);
    payload.extend_from_slice(&32u32.to_le_bytes());
    payload.extend_from_slice(&0u32.to_le_bytes());
    payload.extend_from_slice(&PSK_READ_FLAGS.to_le_bytes());
    payload.extend_from_slice(&0u32.to_le_bytes());
    message(cmd::PRESET_PSK_READ, &payload)
}

// ---------------------------------------------------------------- replies

/// The command a [`cmd::ACK`] frame acknowledges, and its status byte.
pub fn parse_ack(c: &Command) -> Option<(u8, u8)> {
    if c.cmd == cmd::ACK && c.payload.len() >= 2 {
        Some((c.payload[0], c.payload[1]))
    } else {
        None
    }
}

/// The firmware string from a [`cmd::FIRMWARE_VERSION`] reply (up to the NUL).
pub fn parse_firmware_version(c: &Command) -> Option<String> {
    if c.cmd != cmd::FIRMWARE_VERSION {
        return None;
    }
    let end = c
        .payload
        .iter()
        .position(|&b| b == 0)
        .unwrap_or(c.payload.len());
    Some(String::from_utf8_lossy(&c.payload[..end]).into_owned())
}

/// The 32-byte PSK (PMK) hash from a [`cmd::PRESET_PSK_READ`] reply. Reply body
/// is `status(1) | flags(4) | length(4) | hash(32)`.
pub fn parse_psk_hash(c: &Command) -> Option<[u8; 32]> {
    if c.cmd != cmd::PRESET_PSK_READ || c.payload.first() != Some(&0) || c.payload.len() < 9 + 32 {
        return None;
    }
    let mut out = [0u8; 32];
    out.copy_from_slice(&c.payload[9..9 + 32]);
    Some(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    // Real bytes captured from the target sensor (docs/fingerprint.md).

    #[test]
    fn firmware_request_matches_captured_bytes() {
        assert_eq!(
            firmware_version_request(),
            vec![0xa0, 0x06, 0x00, 0xa6, 0xa8, 0x03, 0x00, 0x00, 0x00, 0xff]
        );
    }

    #[test]
    fn psk_read_request_matches_captured_bytes() {
        assert_eq!(
            preset_psk_read_request(),
            vec![
                0xa0, 0x14, 0x00, 0xb4, 0xe4, 0x11, 0x00, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                0x00, 0x01, 0x00, 0x02, 0xbb, 0x00, 0x00, 0x00, 0x00, 0xd7
            ]
        );
    }

    #[test]
    fn decodes_captured_ack() {
        let ack = [0xa0, 0x06, 0x00, 0xa6, 0xb0, 0x03, 0x00, 0xa8, 0x03, 0x4c];
        let c = decode_message(&ack).unwrap();
        assert_eq!(parse_ack(&c), Some((0xa8, 0x03)));
    }

    #[test]
    fn decodes_captured_firmware_reply() {
        // "GFUSB_GM168SEC_APP_10019\0"
        let reply = [
            0xa0, 0x1d, 0x00, 0xbd, 0xa8, 0x1a, 0x00, 0x47, 0x46, 0x55, 0x53, 0x42, 0x5f, 0x47,
            0x4d, 0x31, 0x36, 0x38, 0x53, 0x45, 0x43, 0x5f, 0x41, 0x50, 0x50, 0x5f, 0x31, 0x30,
            0x30, 0x31, 0x39, 0x00, 0x6a,
        ];
        let c = decode_message(&reply).unwrap();
        assert_eq!(
            parse_firmware_version(&c).as_deref(),
            Some("GFUSB_GM168SEC_APP_10019")
        );
    }

    #[test]
    fn decodes_captured_psk_hash_reply() {
        // e4 reply body: status(00) flags(01 00 02 bb) length(20 00 00 00) hash(32)
        let mut reply = vec![
            0xe4, 0x2a, 0x00, 0x00, 0x01, 0x00, 0x02, 0xbb, 0x20, 0x00, 0x00, 0x00,
        ];
        let hash: [u8; 32] = [
            0x46, 0x79, 0xf4, 0x25, 0xa7, 0x38, 0xf7, 0xd6, 0xbd, 0x75, 0x9d, 0x46, 0xff, 0xc0,
            0xff, 0x6a, 0xab, 0x1f, 0x3f, 0xb5, 0x71, 0x3c, 0x52, 0x1b, 0x4a, 0xac, 0x38, 0x72,
            0x2c, 0x0d, 0x88, 0x97,
        ];
        reply.extend_from_slice(&hash);
        // Wrap as a full packet and round-trip through decode.
        let packet = pack(FLAGS_MESSAGE, &{
            // re-encode with a correct body checksum
            encode_command(reply[0], &reply[3..], true)
        });
        let c = decode_message(&packet).unwrap();
        assert_eq!(parse_psk_hash(&c), Some(hash));
    }

    #[test]
    fn round_trips_arbitrary_command() {
        let msg = message(0xa2, &[1, 2, 3, 4]);
        let c = decode_message(&msg).unwrap();
        assert_eq!(c.cmd, 0xa2);
        assert_eq!(c.payload, vec![1, 2, 3, 4]);
    }

    #[test]
    fn detects_corruption() {
        let mut msg = firmware_version_request();
        let last = msg.len() - 1;
        msg[last] ^= 0xFF; // corrupt the body checksum
        assert_eq!(decode_message(&msg), Err(ProtoError::BadBodyChecksum));

        let mut p = firmware_version_request();
        p[3] ^= 0xFF; // corrupt the header checksum
        assert_eq!(unpack(&p), Err(ProtoError::BadHeaderChecksum));
    }
}
