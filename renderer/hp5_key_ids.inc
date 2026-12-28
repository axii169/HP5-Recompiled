// FNV-1a over the original 4 KiB Xbox tiles in key slot order.
static constexpr uint64_t glyphHashes[] = {
  0xb4416b65c43321eeULL, // tf_button_a
  0x5a476d3b6b3c847aULL, // tf_button_b
  0xe391fb456254655eULL, // tf_button_x
  0x0febf75c9be72b43ULL, // tf_button_y
  0x7d5589a5fcfb7585ULL, // tf_button_l1
  0x48eefdffa8ded3d2ULL, // tf_button_r1
  0xf23518c8faf2230dULL, // tf_button_l2
  0xb6c9712c97a6b6acULL, // tf_button_r2
  0xaa01674d05664930ULL, // tf_button_select
  0x2a92709505b6ce17ULL, // tf_axis_left
  0x90b3f11b12e4e1c8ULL, // tf_axis_right
  0x288948399a493bbbULL, // dpad_updown
  0xf42ec4d6547d0511ULL, // dpad_left
  0x7fa0b4391f5cc08eULL, // dpad_right
};
