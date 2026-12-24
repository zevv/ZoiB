"""Pinned ZOIA 5.41 image and stock memory available to ZoiB."""
VERSION = '0541'
SIZE = 1214544
SHA256 = '2100bd0278cae2bfe9d099bd066290f28aa35c64508dffdaee052d9f19f14593'
# A release within this major must not require reflashing the pedal.
RESIDENT_REVISION = 2
RESIDENT_SHA256 = '7b350bc75b8ce476b847ef878f499c3d8f7077b1a60a494dc64c187efa2cced5'
CONFIG = 0x0106c6a0
STOCK_TITLE = b'Config (%d.%02d)\0\0\0\0'

# Stock SDRAM code, excluding heaps, I/O and package RAM.
CODE_START = 0x00000004
CODE_END = 0x0008a914
SCRATCH = {'base': 0x00ee0000, 'limit': 0x00ef0000}

# Stock requests a second L1 heap with a duplicate ID. The allocator rejects
# it, leaving the rest of data B available for one NAM instance's histories.
L1_B_FREE = 0xff9053b8
L1_B_END = 0xff908000

# The resident replaces the hidden mock module. Only these file-backed bytes
# are available, in this order for the digest.
ZOIB_ID = 250
RANGES = ((0x00079470, 0x000799f0, 'code'),
          (0x0109d5e4, 0x0109d614, 'data'),
          (0x0109d620, 0x0109d694, 'data'),
          (0x0109d6b8, 0x0109d794, 'data'))
RANGES_SHA256 = 'edeb70aab4460fc83404100faaf7da1bc58fb3f110857d4df15204cf036cffb9'
