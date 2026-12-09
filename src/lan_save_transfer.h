#ifndef FALLOUT_LAN_SAVE_TRANSFER_H_
#define FALLOUT_LAN_SAVE_TRANSFER_H_

namespace fallout {

// Runs the modal LAN QR-Code Wireless Save Transfer screen.
// Starts a temporary non-blocking local HTTP server protected by a one-time
// 6-digit PIN while open, and tears down all sockets immediately upon close.
void muiLanSaveTransferRun();

} // namespace fallout

#endif /* FALLOUT_LAN_SAVE_TRANSFER_H_ */
