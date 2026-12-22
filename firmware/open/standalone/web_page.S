.section .rodata.nx_web_page, "a", %progbits
.global nx_web_page_start, nx_web_page_end
nx_web_page_start:
    .incbin NX_WEB_PAGE
nx_web_page_end:
