# AegisFS 2.0 — Tài Liệu Hướng Dẫn & Phân Tích Kỹ Thuật Toàn Diện (Từ Cơ Bản Đến Chuyên Sâu)

> **Tài liệu này là gì?** Hướng dẫn từng bước đầy đủ về **AegisFS 2.0** — Hệ thống tập tin phân tán độ sẵn sàng cao lấy cảm hứng từ AFS, hỗ trợ làm việc ngoại tuyến 5 phút (300 giây) và tự động phục hồi, được viết hoàn toàn bằng ngôn ngữ **C11** (**21.504 dòng** trên toàn bộ `include/`, `src/`, `deploy/`, `tests/`, trong đó **16.082 dòng** mã nguồn C/Web thực thi và tiêu đề).  
> **Dành cho ai?** Được sắp xếp theo lộ trình từ dễ đến khó để **người hoàn toàn chưa biết gì** cũng có thể đọc từ Phần I–II và hiểu rõ toàn bộ dự án, trong khi kỹ sư và hội đồng chấm thi có thể đi sâu ở Phần III–V xuống tận từng byte tiêu đề 32 byte, giao dịch SQLite, thứ tự khóa đa luồng và từng dòng mã nguồn.  
> **Môn học:** Hệ Thống Phân Tán — USTH (`261ICT3012.L1`) — Đồ án giữa kỳ (Chủ đề 6)  
> **Phiên bản tiếng Anh:** [DOC.md](./DOC.md)

---

## Cách Đọc Tài Liệu Này

- **Nếu bạn mới tìm hiểu về Hệ thống phân tán hoặc dự án này:** Hãy đọc **Phần I** (Mục 1–4) và **Phần II** (Mục 5–6). Bạn sẽ nắm chắc mọi thuật ngữ, vai trò từng nút mạng, các luồng hoạt động và kịch bản demo.
- **Nếu bạn muốn nhìn thấy từng tính năng chạy qua đúng tệp mã nguồn nào:** Hãy đọc **Mục 5.0–5.6** (sơ đồ luồng gắn tên từng tệp `.c`/`.js`) và **Phần III** (Mục 7–8).
- **Nếu bạn muốn phân tích sâu giao thức, cơ sở dữ liệu, bảo mật, biên dịch và kiểm thử:** Hãy đọc **Phần IV** (Mục 9–14) và **Phần V** (Mục 15–19).

---

## Mục Lục

### Phần I — Bức Tranh Tổng Quan Cho Người Mới Bắt Đầu
1. [AegisFS 2.0 Là Gì? (Giải Thích Đơn Giản & Ví Dụ Đời Thực)](#1-aegisfs-20-là-gì-giải-thích-đơn-giản--ví-dụ-đời-thực)
2. [Từ Điển Thuật Ngữ Cho Người Mới Bắt Đầu](#2-từ-điển-thuật-ngữ-cho-người-mới-bắt-đầu)
3. [Kiến Trúc Hệ Thống & Giải Thích Chi Tiết Từng Nút Mạng](#3-kiến-trúc-hệ-thống--giải-thích-chi-tiết-từng-nút-mạng)
4. [Công Nghệ Sử Dụng & Ý Nghĩa Học Thuật / Thực Tiễn](#4-công-nghệ-sử-dụng--ý-nghĩa-học-thuật--thực-tiễn)

### Phần II — Hệ Thống Vận Hành Thực Tế (Các Luồng Hoạt Động & Demo)
5. [Các Luồng Hoạt Động Đầu-Cuối Kèm Sơ Đồ Tệp Mã Nguồn (Từ Tổng Quan Đến Từng File Code)](#5-các-luồng-hoạt-động-đầu-cuối-kèm-sơ-đồ-tệp-mã-nguồn-từ-tổng-quan-đến-từng-file-code)
   - [5.0 Bản Đồ Tổng Thể Nối Toàn Bộ Tệp Mã Nguồn Trong Dự Án](#50-bản-đồ-tổng-thể-nối-toàn-bộ-tệp-mã-nguồn-trong-dự-án)
   - [5.1 Luồng Khởi Động Cụm & Xác Thực Kết Nối (Bootstrap & Auth)](#51-luồng-khởi-động-cụm--xác-thực-kết-nối-bootstrap--auth)
   - [5.2 Luồng Tải Tệp Lên, Nhân Bản RF=2 & Báo Hủy Bộ Nhớ Đệm AFS](#52-luồng-tải-tệp-lên-nhân-bản-rf2--báo-hủy-bộ-nhớ-đệm-afs)
   - [5.3 Luồng Tải Tệp Xuống (Đệm Cục Bộ So Với Chuyển Đổi Dự Phòng & Xóa Bản Hỏng Bit-Rot)](#53-luồng-tải-tệp-xuống-đệm-cục-bộ-so-với-chuyển-đổi-dự-phòng--xóa-bản-hỏng-bit-rot)
   - [5.4 Luồng Ngoại Tuyến 5 Phút (300 Giây), Khởi Động Lại, Tái Định Căn & Giải Quyết Xung Đột Trên Web](#54-luồng-ngoại-tuyến-5-phút-300-giây-khởi-động-lại-tái-định-căn--giải-quyết-xung-đột-trên-web)
   - [5.5 Luồng Nhịp Tim, Sập Nút Lưu Trữ, Kiểm Kê Khi Quay Lại & Tự Phục Hồi RF=2](#55-luồng-nhịp-tim-sập-nút-lưu-trữ-kiểm-kê-khi-quay-lại--tự-phục-hồi-rf2)
   - [5.6 Luồng Giám Sát Thời Gian Thực & Hỏi Song Song Trên Giao Diện Web](#56-luồng-giám-sát-thời-gian-thực--hỏi-song-song-trên-giao-diện-web)
6. [Demo Hoạt Động Như Thế Nào, Giải Thích Giao Diện & Cách Nhìn Thấy RPC?](#6-demo-hoạt-động-như-thế-nào-giải-thích-giao-diện--cách-nhìn-thấy-rpc)
   - [6.0 Giới Thiệu Giao Diện Từng Màn Hình & Cách Chứng Minh RPC Trực Tiếp *(Trình Bày Trước Khi Demo!)*](#60-giới-thiệu-giao-diện-từng-màn-hình--cách-chứng-minh-rpc-trực-tiếp-trình-bày-trước-khi-demo)
   - [6.1 Chế Độ A — Phòng Thí Nghiệm Sự Cố Docker 6 Container Tại Chỗ (Kịch Bản 1–5)](#61-chế-độ-a--phòng-thí-nghiệm-sự-cố-docker-6-container-tại-chỗ-kịch-bản-15)
   - [6.2 Chế Độ B — Trình Diễn Nhiều Laptop Trên Đám Mây AWS EC2 (Kịch Bản 6)](#62-chế-độ-b--trình-diễn-nhiều-laptop-trên-đám-mây-aws-ec2-kịch-bản-6)
   - [6.3 Ý Nghĩa Của Bộ Demo Này](#63-ý-nghĩa-của-bộ-demo-này)

### Phần III — Bản Đồ Dự Án & Cách Các Tệp Mã Nguồn Kết Nối Với Nhau
7. [Cấu Trúc Thư Mục Toàn Bộ Dự Án](#7-cấu-trúc-thư-mục-toàn-bộ-dự-án)
8. [Các Tệp Mã Nguồn Kết Nối & Phối Hợp Hoạt Động Ra Sao?](#8-các-tệp-mã-nguồn-kết-nối--phối-hợp-hoạt-động-ra-sao)
   - [8.1 Sơ Đồ Liên Kết Khi Biên Dịch](#81-sơ-đồ-liên-kết-khi-biên-dịch)
   - [8.2 Ma Trận Phối Hợp Giữa Các Mô-Đun Khi Chạy](#82-ma-trận-phối-hợp-giữa-các-mô-đun-khi-chạy)
   - [8.3 Cây Gọi Hàm Trực Tiếp Từ Tệp Này Sang Tệp Khác Trong Từng Tiến Trình](#83-cây-gọi-hàm-trực-tiếp-từ-tệp-này-sang-tệp-khác-trong-từng-tiến-trình)
   - [8.4 Chuỗi Tệp Xuyên Tiến Trình Trong 4 Tình Huống Thực Tế](#84-chuỗi-tệp-xuyên-tiến-trình-trong-4-tình-huống-thực-tế)

### Phần IV — Phân Tích Chuyên Sâu Bên Trong & Đi Qua Từng Dòng Mã Nguồn
9. [Lưu Trữ Dữ Liệu: Cơ Sở Dữ Liệu SQLite3 WAL & Bố Cục Trên Ổ Đĩa](#9-lưu-trữ-dữ-liệu-cơ-sở-dữ-liệu-sqlite3-wal--bố-cục-trên-ổ-đĩa)
10. [Giao Thức Mạng Nhị Phân TCP RPC & Bảng Mã Lỗi](#10-giao-thức-mạng-nhị-phân-tcp-rpc--bảng-mã-lỗi)
11. [Giải Thích Chi Tiết Từng Mô-Đun & Từng Dòng Mã Nguồn](#11-giải-thích-chi-tiết-từng-mô-đun--từng-dòng-mã-nguồn)
    - [11.1 Các Tệp Tiêu Đề Hợp Đồng Chung (`include/`)](#111-các-tệp-tiêu-đề-hợp-đồng-chung-include)
    - [11.2 Thư Viện Tĩnh Dùng Chung (`src/common/` → `libaegis_common.a`)](#112-thư-viện-tĩnh-dùng-chung-srccommon--libaegis_commona)
    - [11.3 Máy Chủ Điều Phối Vice Coordinator (`src/coordinator/` → `bin/aegis-coordinator`)](#113-máy-chủ-điều-phối-vice-coordinator-srccoordinator--binaegis-coordinator)
    - [11.4 Nút Lưu Trữ Storage Node (`src/storage/` → `bin/aegis-storage`)](#114-nút-lưu-trữ-storage-node-srcstorage--binaegis-storage)
    - [11.5 Trợ Lý Máy Khách Venus Client (`src/client/` → `bin/aegis-client`)](#115-trợ-lý-máy-khách-venus-client-srcclient--binaegis-client)
    - [11.6 Giao Diện Web Cục Bộ & Cầu Nối HTTP (`src/ui/`)](#116-giao-diện-web-cục-bộ--cầu-nối-http-srcui)
12. [Mô Hình Đa Luồng, Thứ Tự Khóa & An Toàn Bộ Nhớ / Khi Sập Nguồn](#12-mô-hình-đa-luồng-thứ-tự-khóa--an-toàn-bộ-nhớ--khi-sập-nguồn)
13. [Kiến Trúc Bảo Mật & Phòng Chống Tấn Công](#13-kiến-trúc-bảo-mật--phòng-chống-tấn-công)
14. [Các Trường Hợp Biên & Kỹ Thuật Bảo Vệ Tinh Tế](#14-các-trường-hợp-biên--kỹ-thuật-bảo-vệ-tinh-tế)

### Phần V — Biên Dịch, Triển Khai, Kiểm Thử & Quản Trị Dự Án
15. [Hệ Thống Biên Dịch (`Makefile`) & Danh Sách Đầy Đủ Biến Môi Trường](#15-hệ-thống-biên-dịch-makefile--danh-sách-đầy-đủ-biến-môi-trường)
16. [Triển Khai: Docker Chaos Lab & Đám Mây AWS EC2 (Tối Ưu Chi Phí)](#16-triển-khai-docker-chaos-lab--đám-mây-aws-ec2-tối-ưu-chi-phí)
17. [Kiểm Thử & Đảm Bảo Chất Lượng (Kiểm Thử Đơn Vị + Kiểm Thử Sự Cố Tự Động)](#17-kiểm-thử--đảm-bảo-chất-lượng-kiểm-thử-đơn-vị--kiểm-thử-sự-cố-tự-động)
18. [Giám Sát, Ghi Nhật Ký & Bảng Điều Khiển Trực Quan](#18-giám-sát-ghi-nhật-ký--bảng-điều-khiển-trực-quan)
19. [Giới Hạn Thực Tế, Hướng Phát Triển & Phân Công 7 Thành Viên](#19-giới-hạn-thực-tế-hướng-phát-triển--phân-công-7-thành-viên)

---

# Phần I — Bức Tranh Tổng Quan Cho Người Mới Bắt Đầu

## 1. AegisFS 2.0 Là Gì? (Giải Thích Đơn Giản & Ví Dụ Đời Thực)

Hãy tưởng tượng bạn và đồng đội cùng làm việc chung trên một kho tài liệu từ các chiếc laptop khác nhau — giống như **Google Drive** hoặc **Dropbox** — nhưng toàn bộ hệ thống được lập trình từ đầu bằng **ngôn ngữ C11**, để có thể sống sót an toàn qua cả **5 phút mất mạng Internet** lẫn **sự cố sập/hỏng ổ cứng máy chủ lưu trữ** mà không bao giờ mất dữ liệu.

### Hãy Hình Dung AegisFS Như Một Mạng Lưới Thư Viện Thông Minh
- **Máy Chủ Điều Phối — Coordinator ("Thủ thư trưởng" / Vice):** Giữ cuốn sổ mục lục gốc (`coordinator.db`) ghi tên từng tệp, số phiên bản hiện tại, mã vân tay chống hỏng (`SHA-256`) và tệp đang nằm ở những nhà kho nào. Thủ thư trưởng **không tự ôm tệp trên người**.
- **3 Nút Lưu Trữ — Storage Nodes ("3 Nhà kho độc lập"):** Mỗi nhà kho (`aegis-storage`) có ổ đĩa tách biệt. Mọi phiên bản tệp luôn được lưu đồng thời tại **2 nhà kho khác nhau** (`RF = 2`), giữ nhà kho thứ 3 làm kho dự phòng.
- **Trợ Lý Máy Khách Trên Laptop A, B, C... — Client Agent ("Trợ lý cá nhân" / Venus):** Mỗi laptop chạy cùng một chương trình trợ lý (`aegis-client`), có giá sách cục bộ (`cache/`), hộp thư chờ gửi (`pending/`), và bảng điều khiển trên trình duyệt (`http://localhost:8081`).
  - Khi bạn tải tệp về, trợ lý cất bản sao đã xác thực lên giá sách (`cache/`). Lần mở sau lấy **ngay lập tức với 0 lần gọi mạng (`0 RPC`)**.
  - Nếu Wi-Fi ngắt suốt **5 phút (300 giây)**, trợ lý tự nhận biết qua gói `OP_PING` trong 3–5 giây, vẫn cho phép **xem, mở và sửa cả những tệp đang chờ gửi lẫn tệp trong `cache/`** (kèm nhãn cảnh báo `STALE_UNVERIFIED`), và cất mọi thay đổi vào **hộp thư chờ (`pending/` + `local.db`)** — sống sót an toàn qua cả khởi động lại máy!
  - Khi Wi-Fi có lại, trợ lý tự đồng bộ lần lượt theo thứ tự vào trước ra trước (FIFO), đồng thời tự **tái định căn phiên bản gốc** cho các bản sửa nối tiếp để không tự gây xung đột với chính mình. Nếu đồng đội đã chốt bản `v2` trong lúc bạn mất mạng, Coordinator **giữ nguyên bản `v2` VÀ lưu bản sửa của bạn thành tệp xung đột riêng** (`report.conflict-client-a-<ts>.txt`) — sau đó cho phép bạn mở hộp thoại so sánh song song ngay trên Web UI để chọn giữ bản nào hoặc tự gộp!
  - Nếu Nhà kho số 2 sập nguồn hoặc bị hỏng dữ liệu âm thầm (*bit-rot*), người đọc tự động chuyển sang lấy bản sạch ở Nhà kho số 1, còn Coordinator tự sao chép sang Nhà kho số 3 sau ~10 giây để khôi phục đủ 2 bản sao.

### 5 Bài Toán Cốt Lõi Mà AegisFS 2.0 Giải Quyết
1. **Chia Sẻ Tệp Giữa Nhiều Máy Khách Độc Lập (`2+`):** Tải lên, tải xuống, mở xem và chỉnh sửa tệp xuyên qua mạng LAN hoặc Internet mã hóa TLS.
2. **Đọc Cục Bộ Tức Thì & Tự Động Hủy/Xác Thực Lại Đệm (AFS):** Đọc tệp sạch ở tốc độ đĩa (`0 RPC`) trong khi máy chủ chủ động báo hủy (`OP_EVENT_PUSH`) khi có người sửa, và tự khôi phục nhãn `VALID` khi có mạng lại nếu tệp không đổi.
3. **Làm Việc Ngoại Tuyến Thật Sự Suốt 5 Phút (300 Giây):** Đọc, mở và sửa nối tiếp cả tệp đệm lẫn tệp đang xếp hàng qua sự cố cắt mạng thật và khởi động lại tiến trình.
4. **Bảo Toàn Xung Đột Không Mất Dữ Liệu + Giải Quyết Trực Quan Trên Web:** Không bao giờ âm thầm ghi đè công sức của đồng đội; hỗ trợ gộp trực tiếp ngay trên giao diện trình duyệt.
5. **Chịu Lỗi Ổ Cứng & Tự Động Phục Hồi (`RF = 2`):** Chịu được việc sập nút hoặc hỏng bit với chuyển đổi dự phòng tức thì, tự xóa bản hỏng và sao lưu bù sang nút thứ 3.

---

## 2. Từ Điển Thuật Ngữ Cho Người Mới Bắt Đầu

| Thuật Ngữ | Giải Thích Dễ Hiểu Trong AegisFS 2.0 |
| :--- | :--- |
| **Hệ thống tệp phân tán (DFS)** | Kho lưu trữ trải trên nhiều máy tính nhưng hiển thị với người dùng như một hệ thống tệp thống nhất. |
| **AFS (Andrew File System)** | Kiến trúc hệ thống tệp phân tán kinh điển đưa ra mô hình **Vice** (máy chủ), **Venus** (trợ lý máy khách), lưu đệm toàn tệp và thông báo hủy đệm. |
| **Coda** | Hệ thống kế thừa AFS, bổ sung khả năng **làm việc khi mất mạng (ngoại tuyến)** và tự đồng bộ lại khi có mạng. |
| **Coordinator (`Vice`)** | Chương trình điều phối trung tâm (`aegis-coordinator`): quản lý tên tệp, phiên bản, sức khỏe nút, xung đột, callback và tự phục hồi. |
| **Client Agent (`Venus`)** | Chương trình máy khách (`aegis-client`) chạy trên mỗi máy người dùng: quản lý bộ nhớ đệm, trạng thái mạng, hàng đợi ngoại tuyến, bộ đồng bộ FIFO và giao diện Web (`:8081`). |
| **Storage Node (Nút lưu trữ)** | Một trong 3 máy chủ lưu trữ độc lập (`aegis-storage`) giữ các đối tượng tệp bất biến theo phiên bản trên ổ đĩa riêng. |
| **RPC (Gọi thủ tục từ xa)** | Gửi lệnh gọi chức năng qua mạng. AegisFS tự thiết kế giao thức **TCP RPC nhị phân 32 byte**. |
| **Bộ nhớ đệm toàn tệp (`cache/`)** | Cất trọn vẹn tệp đã tải (`cache/<file_id>`) để những lần đọc lại sau tốn `0` lần gọi mạng. |
| **Thông báo hủy đệm (`OP_EVENT_PUSH`)** | Cơ chế Coordinator chủ động đẩy tin báo về các máy khách đang theo dõi khi tệp bị người khác sửa, chuyển bản đệm của họ sang `INVALIDATED`. |
| **`STALE_UNVERIFIED`** | Nhãn cảnh báo khi đọc tệp đệm hoặc tệp chờ gửi lúc mất mạng (`OFFLINE`) — vẫn đọc được, nhưng chưa kiểm tra được máy chủ có bản mới hơn chưa. Tự động trở lại `VALID` khi có mạng nếu SHA-256 trên máy chủ không đổi. |
| **Hàng đợi ngoại tuyến (`pending/`)** | Hộp thư chờ bền vững (`pending/<op_id>` + bảng `pending_ops` SQLite) giữ các thao tác `PENDING` qua cắt mạng và khởi động lại cho tới khi máy chủ xác nhận chốt. |
| **`operation_id` & Tính lũy đẳng** | Mã `UUID v4` duy nhất cho mỗi lần tải lên. Nếu gửi lại trùng `operation_id`, máy chủ trả về `OP_STATUS_DEDUP` mà không ghi trùng hay tăng nhầm phiên bản. |
| **`base_version` & Tệp xung đột** | Phiên bản gốc máy khách dựa vào để sửa (`0` với tệp mới). Nếu máy chủ đã lên phiên bản mới hơn, máy chủ giữ bản hiện tại và lưu bản sửa cũ thành `<tên>.conflict-<client>-<ts>.<đuôi>`. |
| **Tái định căn nối tiếp (Follow-up Rebase)** | Sau khi một tác vụ ngoại tuyến được chốt hoặc sinh bản xung đột, `syncer_rebase_followups` tự cập nhật `base_version` cho các bản sửa nối tiếp đang chờ để không tự xung đột với chính mình. |
| **`RF = 2` & Tự phục hồi** | Mọi phiên bản luôn nằm trên **2 Nút lưu trữ khác nhau**. **Failover** chuyển đọc sang bản sao thứ 2 ngay lập tức; **Tự phục hồi** chép bù sang nút thứ 3 sau ~10 giây mất nhịp tim. |
| **Loại bỏ bản sao hỏng bit (Bit-Rot Eviction)** | Khi đọc phát hiện lệch `SHA-256`, Coordinator chuyển sang nút thứ 2 lấy bản sạch và xóa bản hỏng khỏi DB lẫn đĩa của nút lỗi để luồng phục hồi chữa lại sau. |
| **Nhịp tim (`OP_STORAGE_HB`)** | Tín hiệu sống gửi mỗi 3 giây (kèm danh sách kiểm kê đĩa khi khởi động/quay lại) từ mỗi Nút lưu trữ lên Coordinator. |
| **SQLite Chế Độ WAL** | CSDL nhúng (`coordinator.db` / `local.db`) dùng nhật ký ghi trước để an toàn khi sập nguồn và cho phép API thống kê đọc không khóa luồng ghi. |
| **TLS (`TLSv1.2+`) & Bearer Token** | **TLS** mã hóa kết nối TCP/HTTP; **Bearer Token** xác thực máy khách (`OP_AUTH_HANDSHAKE`) và HTTP API (`Authorization: Bearer ...`) theo thời gian hằng số. |

---

## 3. Kiến Trúc Hệ Thống & Giải Thích Chi Tiết Từng Nút Mạng

```mermaid
flowchart TB
    subgraph ClientA["Máy Khách A (Trợ Lý Venus — aegis-client)"]
        UI_A["Bảng Điều Khiển Web Cục Bộ (:8081)<br/>ui_http.c + index.html/app.js/styles.css"]
        THREADS_A["4 Luồng Chạy Nền:<br/>state_ping · state_watch · syncer · ui_http"]
        CLI_A["Lệnh Dòng Lệnh CLI:<br/>upload · download · ls · status · sync"]
        STORE_A[("local.db (SQLite WAL)<br/>cache/ · pending/ · tmp/ · sync.lock")]
        UI_A <-->|"HTTP/JSON (/local/*)"| THREADS_A
        THREADS_A <--> STORE_A
        CLI_A <-->|"flock(sync.lock) + WAL"| STORE_A
    end

    subgraph ClientB["Máy Khách B, C... (Cấu Tạo Giống Hệt Máy Khách A — Vẽ Thu Gọn)"]
        UI_B["Bảng Điều Khiển Web Cục Bộ (:8082 / :8083...)"]
        THREADS_B["aegis-client B, C... (Trợ Lý Venus)"]
        STORE_B[("local.db + cache/ + pending/ riêng")]
        UI_B <--> THREADS_B <--> STORE_B
    end

    subgraph ViceCluster["Cụm Điều Phối Vice + Tầng Lưu Trữ"]
        COORD["aegis-coordinator (Điều Phối Trung Tâm)<br/>:9000 TCP RPC Nhị Phân (32 luồng xử lý)<br/>:8080 HTTP/JSON API (api_status.c)<br/>CallbackHub (luồng gửi riêng từng máy)<br/>Luồng Tự Phục Hồi (quét mỗi 3 giây)"]
        CDB[("coordinator.db (SQLite WAL)<br/>files · replicas · operations · storage_nodes")]
        COORD <--> CDB

        subgraph StorageTier["3 Nút Lưu Trữ Độc Lập (Sao Lưu Toàn Tệp RF=2)"]
            S1["aegis-storage 1 (:9101)<br/>8 luồng xử lý + nhịp tim 3 giây<br/>objects/{uuid}_v{ver}.dat"]
            S2["aegis-storage 2 (:9102)<br/>Ổ Đĩa Tách Biệt"]
            S3["aegis-storage 3 (:9103)<br/>Ổ Đĩa Tách Biệt"]
        end

        COORD <-->|"OP_PUT_FILE / OP_GET_FILE / OP_DELETE_FILE / OP_STORAGE_HB"| S1
        COORD <-->|"OP_PUT_FILE / OP_GET_FILE / OP_DELETE_FILE / OP_STORAGE_HB"| S2
        COORD <-->|"OP_PUT_FILE / OP_GET_FILE / OP_DELETE_FILE / OP_STORAGE_HB"| S3
    end

    THREADS_A <-->|"TCP RPC Nhị Phân (TLSv1.2+ & Token)<br/>OP_PING · UPLOAD · DOWNLOAD · WATCH_EVENTS"| COORD
    THREADS_B <-->|"TCP RPC Nhị Phân (TLSv1.2+ & Token)"| COORD
    UI_A -.->|"Trình Duyệt Hỏi Thông Số Cụm (/api/*)"| COORD
    UI_B -.->|"Trình Duyệt Hỏi Thông Số Cụm (/api/*)"| COORD
```

### Lý Do Tồn Tại Của Từng Đường Kết Nối Trong Kiến Trúc

| Đường Kết Nối | Giao Thức & Cổng | Lý Do Thiết Kế (Tại Sao Phải Có Đường Này?) |
| :--- | :--- | :--- |
| **`aegis-client` ↔ `aegis-coordinator`** | **TCP RPC Nhị Phân 32B Tự Thiết Kế** (`:9000`, TLSv1.2+ & Token) | Truyền mọi lệnh tệp/metadata (`OP_PING`, `UPLOAD`, `DOWNLOAD`, `LIST`, `GET_VERSION`, `WATCH_EVENTS`) với khung cố định, kiểm tra CRC32 và luồng 64 KiB giữ RAM thấp. |
| **`aegis-coordinator` ↔ 3 Nút Lưu Trữ** | **TCP RPC Nhị Phân 32B** (`:9101–9103` + `:9000` nhịp tim 3s) | Tách sổ metadata (`Vice`) khỏi dữ liệu thô (`RF=2` trên 3 ổ đĩa độc lập) để Coordinator làm trọng tài duy nhất xử lý xung đột, chuyển đổi dự phòng và tự phục hồi. |
| **Trình Duyệt ↔ Máy Khách `ui_http.c`** | **HTTP/1.1 + JSON Cục Bộ** (`127.0.0.1:8081`, `/local/*`) | Nằm ngay bên trong `aegis-client` trên máy người dùng (0 CDN ngoài) nên giao diện vẫn mở bình thường 100% khi mất mạng Wi-Fi suốt 5 phút (`OFFLINE`). |
| **Trình Duyệt → Điều Phối `api_status.c`** | **HTTP/HTTPS JSON Chỉ Đọc** (`:8080`, `/api/*`) | Đọc `coordinator.db` bằng `SQLITE_OPEN_READONLY` + vòng đệm sự kiện `callbacks.c` để vẽ sơ đồ cụm và ma trận `RF=2` mà không bao giờ khóa luồng ghi RPC. |

### Phân Tích Chi Tiết Từng Nút Trong Cụm

> **Vì sao có thể thêm Máy khách C, D... dễ dàng?** Tất cả các máy khách đều chạy **cùng một tệp thực thi `aegis-client`** — điểm khác biệt duy nhất chỉ nằm ở cấu hình định danh (`AEGIS_CLIENT_ID`), thư mục dữ liệu (`AEGIS_DATA_DIR`) và cổng Web cục bộ (`AEGIS_UI_PORT`, chỉ cần đổi khi chạy chung 1 máy tính). Trung tâm `CallbackHub` giữ danh sách máy khách bằng danh sách liên kết động. Do mỗi kết nối dài hạn `OP_WATCH_EVENTS` hiện giữ 1 luồng trong nhóm 32 luồng của Coordinator, cấu hình mặc định phục vụ mượt ~15–20 máy khách `daemon` trực tuyến cùng lúc.

| Nút / Tiến Trình | Vai Trò Dễ Hiểu | Các Mô-Đun Mã C Bên Trong | Cổng Mạng (Vào / Ra) | Luồng Xử Lý & Dữ Liệu Ổ Đĩa | Hành Vi Khi Gặp Sự Cố |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Máy Chủ Điều Phối (`aegis-coordinator`)** | **Thủ thư trưởng (Vice):** Sổ mục lục tệp, phân xử xung đột, phát thông báo hủy đệm, điều phối `RF=2` và tự phục hồi. | `coord_main.c`, `coord_db.c`, `coord_service.c`, `callbacks.c`, `api_status.c`, `replication.c`, `repair.c` + `libaegis_common.a` | **Vào:** `:9000` RPC nhị phân (hỗ trợ TLS), `:8080` HTTP/HTTPS JSON<br>**Ra:** `:9101–9103` tới các Nút lưu trữ | Vòng lặp `poll()` + nhóm `32` luồng (`256` hàng chờ) + luồng HTTP + luồng Tự phục hồi + 1 luồng gửi mỗi máy theo dõi.<br>**Ổ đĩa:** `coordinator.db` (WAL) + `tmp/`. | Máy khách phát hiện `OP_PING` lỗi trong `<= 5s`, chuyển `OFFLINE`, đọc tiếp tệp đệm/chờ (`STALE_UNVERIFIED`) và xếp hàng bản sửa. Khi khởi động lại, WAL giữ nguyên metadata & máy khách tự đồng bộ lại an toàn nhờ chống trùng `operation_id`. |
| **Lưu Trữ 1, 2, 3 (`aegis-storage`)** | **3 Nhà kho độc lập:** Kho lưu đối tượng bất biến gắn UUID (`RF = 2`). | `storage_main.c`, `disk.c` + `libaegis_common.a` | **Vào:** `:9101`/`:9102`/`:9103` CHỈ nhận từ Coordinator (chặn Internet trong VPC)<br>**Ra:** `:9000` nhịp tim 3s | Vòng lặp `poll()` + nhóm `8` luồng (`64` hàng chờ) + luồng `send_heartbeats`.<br>**Ổ đĩa:** phân vùng riêng `objects/<file_id>_v<ver>.dat` + `tmp/`. | **1 nút sập:** Đọc chuyển dự phòng ngay sang nút còn sống (0 lỗi). Sau ~10s (`10.000 ms`), Coordinator đánh dấu `OFFLINE` và tự sao chép bù sang nút thứ 3.<br>**Quay lại với đĩa trống:** Kiểm kê khởi động dọn sạch bản ghi ma *trước khi* bật `ONLINE`. |
| **Máy Khách A, B, C... (`aegis-client`)** | **Trợ lý cá nhân (Venus):** Bộ nhớ đệm toàn tệp, bộ dò mạng thật, hàng đợi bền vững, đồng bộ FIFO, CLI + Web UI. | `client_main.c`, `cache.c`, `state.c`, `offline_queue.c`, `syncer.c`, `ui_http.c` + `src/ui/web/*` + `libaegis_common.a` | **Vào:** `127.0.0.1:8081` (`:8082`) Web UI & `/local/*`<br>**Ra:** `:9000` RPC nhị phân (TLS+Token); trình duyệt gọi `:8080` `/api/*` | 4 luồng nền: `state_ping_thread`, `state_watch_thread`, `syncer_thread`, `ui_http_thread`. CLI dùng chung `local.db` qua `flock(sync.lock)`.<br>**Ổ đĩa:** `local.db` + `cache/` + `pending/` + `tmp/`. | **Cắt mạng 300s:** Đọc tệp đệm & tệp chờ (`STALE_UNVERIFIED`); xếp hàng bản sửa (`PENDING`).<br>**Khởi động lại:** `local.db` + `pending/` nguyên vẹn; `syncer_recover_inflight()` đưa tác vụ dở về lại `PENDING`. |

---

## 4. Công Nghệ Sử Dụng & Ý Nghĩa Học Thuật / Thực Tiễn

| Tầng Kiến Trúc | Công Nghệ | Vai Trò Cụ Thể | Lý Do Lựa Chọn |
| :--- | :--- | :--- | :--- |
| **Ngôn ngữ lõi** | **C11** (`-Wall -Wextra -Werror -pedantic`) | Toàn bộ 3 dịch vụ + `libaegis_common.a` | Yêu cầu bắt buộc của đề bài (`TODO.md`); làm chủ trực tiếp bộ nhớ, socket và `fsync()` không qua máy ảo. |
| **Đa luồng & Đồng bộ** | **POSIX Threads (`pthreads`)** + `poll()` + `flock()` | Nhóm luồng (`32`/`8`), các luồng nền ping/watch/sync/repair/HTTP, khóa CLI | Gọn nhẹ, chuẩn xác trên Linux, WSL2, Docker, ARM64 EC2 và dừng sạch bằng `pthread_join()`. |
| **Giao thức mạng** | **TCP RPC Nhị Phân 32-Byte Tự Thiết Kế** + HTTP/1.1 | RPC giữa các nút + truyền luồng 64 KiB + API `:8080`/`:8081` JSON | Không phụ thuộc C++ gRPC/Protobuf; kiểm soát chính xác khung gói tin bằng CRC32 và giữ RAM ~64 KiB/luồng tới 50 MiB. |
| **Cơ sở dữ liệu** | **SQLite3 (`libsqlite3`) WAL + JSON1** | `coordinator.db` & `local.db` | Giao dịch nguyên tử `BEGIN IMMEDIATE`, sống sót khi sập nguồn nhờ WAL, và API đọc JSON không khóa luồng ghi. |
| **Mã hóa & Toàn vẹn** | **OpenSSL (`libssl`, `libcrypto`)** + CRC32 | `TLSv1.2+`, EVP SHA-256 theo luồng, UUID v4 `RAND_bytes()`, `CRYPTO_memcmp()` | Tiêu chuẩn công nghiệp sẵn có trên Linux, không kéo thêm thư viện ngoài. |
| **Giao diện Web** | **HTML5 / CSS3 / JS Thuần Không CDN** + SVG | `src/ui/web/{index.html,app.js,styles.css}` | **Không gọi bất kỳ CDN ngoài nào** nên giao diện chạy 100% khi tắt Wi-Fi thật; không cần bước build npm. |
| **Kiểm thử & Đám mây** | **GNU Make**, **ASan + UBSan**, **Docker Compose**, **AWS EC2** | Biên dịch nghiêm ngặt, 7 bộ unit test, Chaos Lab 6 container, cụm AWS Singapore | Bắt lỗi bộ nhớ sớm và chứng minh chịu lỗi ở cả cấp container lẫn máy chủ đám mây thật. |

### Ý Nghĩa Học Thuật & Thực Tiễn
AegisFS 2.0 kết hợp trọn vẹn 3 thiết kế hệ thống phân tán kinh điển trong một mã nguồn C11 dễ đọc:
1. **AFS:** Tách Vice/Venus, bộ nhớ đệm toàn tệp, ngữ nghĩa phiên *đóng-là-cập-nhật*, và thông báo hủy đệm (`OP_WATCH_EVENTS`) kèm dự phòng hỏi 5 giây.
2. **Coda (Vận hành ngoại tuyến):** Chuyển đổi trạng thái dựa trên `OP_PING` thật, đọc ngoại tuyến gắn nhãn `STALE_UNVERIFIED`, hàng đợi bền vững, tái định căn sửa đổi nối tiếp và giữ nguyên bản xung đột.
3. **GFS / HDFS (Nhân bản & Tự phục hồi):** Tách biệt metadata/dữ liệu, lưu đối tượng bất biến theo UUID trên 3 Nút lưu trữ (`RF = 2`), nhịp tim 3 giây, chuyển đổi dự phòng, loại bỏ bản sao hỏng bit và tự phục hồi.

---

# Phần II — Hệ Thống Vận Hành Thực Tế (Các Luồng Hoạt Động & Demo)

## 5. Các Luồng Hoạt Động Đầu-Cuối Kèm Sơ Đồ Tệp Mã Nguồn (Từ Tổng Quan Đến Từng File Code)

Mọi luồng dưới đây nối trực tiếp **bản chất hoạt động** với **đúng tên từng tệp `.c`, `.js`, `.html`, `.h`** thực thi bước đó, giúp bạn tra cứu tức thì luồng chạy từ giao diện xuống tới ổ đĩa.

### 5.0 Bản Đồ Tổng Thể Nối Toàn Bộ Tệp Mã Nguồn Trong Dự Án

```mermaid
flowchart TB
    subgraph WebUI["Trình Duyệt Web (src/ui/web/)"]
        WEB["index.html + styles.css + app.js<br/>Giao diện 3 thẻ · Sơ đồ SVG · Ma trận RF=2 · Hộp thoại gộp xung đột · Hỏi 2s"]
    end

    subgraph ClientProc["Tiến Trình Máy Khách — bin/aegis-client (src/client/ + src/ui/)"]
        C_MAIN["client_main.c<br/>CLI upload/download/ls/sync + Khởi tạo 4 luồng nền"]
        C_UI["ui_http.c (:8081)<br/>Phục vụ Web UI + /local/* JSON + Truyền luồng lên/xuống"]
        C_STATE["state.c<br/>OP_PING 3s + OP_WATCH_EVENTS + Hỏi 5s & Xác thực lại đệm"]
        C_CACHE["cache.c<br/>local.db (cached_files) + cache/ + Đọc chính bản chờ gửi"]
        C_QUEUE["offline_queue.c<br/>Cất tệp an toàn pending/ + Bảng pending_ops"]
        C_SYNC["syncer.c<br/>flock(sync.lock) + Đồng bộ FIFO + Tái định căn nối tiếp + Xóa sau chốt"]
    end

    subgraph CommonLib["Thư Viện Dùng Chung — build/libaegis_common.a (src/common/ + include/)"]
        COM["net.c (TCP/TLS + Luồng 64KiB) · codec.c (Khung 32B)<br/>crypto_hash.c (SHA-256/CRC32/UUID) · auth_config.c (Token/Env)<br/>threadpool.c (Nhóm luồng) · log.c (Nhật ký stderr)"]
    end

    subgraph CoordProc["Tiến Trình Điều Phối — bin/aegis-coordinator (src/coordinator/)"]
        CO_MAIN["coord_main.c (:9000)<br/>Mở SQLite + Nhóm 32 luồng + Vòng poll nhận kết nối"]
        CO_SVC["coord_service.c<br/>Bộ định tuyến 17 mã RPC + TCP keepalive + Thử lại đua tải lên"]
        CO_DB["coord_db.c<br/>SQLite WAL (coordinator.db) · Chống trùng · Tạo tệp xung đột"]
        CO_CB["callbacks.c<br/>CallbackHub · Luồng gửi OP_EVENT_PUSH · Vòng 200 sự kiện"]
        CO_API["api_status.c (:8080)<br/>HTTP/HTTPS JSON1 chỉ đọc (/api/status, files, nodes, events)"]
        CO_REPL["replication.c<br/>Ghi song song RF=2 · Đọc dự phòng · Loại bỏ hỏng bit"]
        CO_REP["repair.c<br/>Nhận nhịp tim · Đối soát ngược · Quét 3s tự phục hồi RF=2"]
    end

    subgraph StorageProc["3 Tiến Trình Lưu Trữ — bin/aegis-storage (src/storage/)"]
        ST_MAIN["storage_main.c (:9101..9103)<br/>Nhóm 8 luồng PUT/GET/DELETE + Nhịp tim 3s + Kiểm kê khởi động"]
        ST_DISK["disk.c<br/>Kiểm tra khóa UUID_vN · Đổi tên nguyên tử · Vòng epoch cắt tỉa"]
    end

    WEB <-->|"HTTP /local/*"| C_UI
    WEB -.->|"HTTP /api/*"| CO_API
    C_MAIN --> C_UI
    C_MAIN --> C_STATE
    C_MAIN --> C_CACHE
    C_MAIN --> C_QUEUE
    C_MAIN --> C_SYNC
    C_UI --> C_STATE
    C_UI --> C_CACHE
    C_UI --> C_QUEUE
    C_STATE -->|"Hủy / Xác thực lại / STALE"| C_CACHE
    C_STATE -->|"Đánh thức sync_cond"| C_SYNC
    C_SYNC --> C_QUEUE
    C_SYNC --> C_CACHE

    C_STATE <-->|"TCP/TLS RPC"| COM
    C_CACHE <-->|"TCP/TLS RPC"| COM
    C_SYNC <-->|"TCP/TLS RPC"| COM
    COM <-->|"TCP/TLS :9000"| CO_MAIN

    CO_MAIN --> CO_SVC
    CO_MAIN --> CO_DB
    CO_MAIN --> CO_CB
    CO_MAIN --> CO_API
    CO_MAIN --> CO_REP
    CO_SVC --> CO_DB
    CO_SVC --> CO_REPL
    CO_SVC --> CO_CB
    CO_SVC --> CO_REP
    CO_API -->|"Chỉ đọc DB + Vòng sự kiện"| CO_DB
    CO_API --> CO_CB
    CO_REP --> CO_DB
    CO_REP --> CO_REPL
    CO_REP --> CO_CB

    CO_REPL <-->|"TCP RPC PUT/GET/DELETE"| ST_MAIN
    ST_MAIN -->|"OP_STORAGE_HB 3s"| CO_SVC
    ST_MAIN --> ST_DISK
```

---

### 5.1 Luồng Khởi Động Cụm & Xác Thực Kết Nối (Bootstrap & Auth)

**Nói một cách dễ hiểu:** Khi khởi động, Coordinator mở cơ sở dữ liệu SQLite WAL và lắng nghe trên 2 cổng (`:9000` RPC và `:8080` HTTP giám sát). Kế tiếp, cả 3 Nút lưu trữ quét ổ đĩa gửi danh sách kiểm kê lên Coordinator *trước khi* nhận lệnh ghi mới. Cuối cùng, mỗi Máy khách mở `local.db`, bật 4 luồng nền và bắt tay `OP_AUTH_HANDSHAKE` (Token + TLS) trên mọi kết nối.

```mermaid
flowchart LR
    subgraph BootCoord["1. Khởi Động Coordinator"]
        BC1["coord_main.c<br/>Đọc env qua auth_config.c<br/>Tắt SIGPIPE qua net.c"] --> BC2["coord_db.c<br/>Mở coordinator.db (WAL)<br/>Tạo 4 bảng chính"]
        BC2 --> BC3["callbacks.c + api_status.c + repair.c<br/>Tạo CallbackHub · Mở HTTP :8080<br/>Chạy luồng tự phục hồi 3s"]
        BC3 --> BC4["threadpool.c + net.c<br/>Tạo 32 worker · Nghe TCP/TLS :9000"]
    end

    subgraph BootStorage["2. Khởi Động 3 Nút Lưu Trữ"]
        BS1["storage_main.c<br/>Đọc env + Khởi tạo disk.c"] --> BS2["disk.c + storage_main.c<br/>Quét thư mục objects/<br/>Gửi kiểm kê OP_STORAGE_HB trước"]
        BS2 --> BS3["threadpool.c + storage_main.c<br/>Mở 8 worker :9101..9103<br/>Bật luồng nhịp tim mỗi 3s"]
    end

    subgraph BootClient["3. Khởi Động Máy Khách"]
        BL1["client_main.c<br/>Đọc env qua auth_config.c"] --> BL2["cache.c + offline_queue.c<br/>Mở local.db (WAL)<br/>Tạo cache/ pending/ tmp/"]
        BL2 --> BL3["client_main.c<br/>Khởi chạy 4 luồng nền:<br/>state_ping · state_watch<br/>syncer · ui_http (:8081)"]
    end

    subgraph AuthStep["4. Bắt Tay Xác Thực Mỗi Kết Nối"]
        AU1["net.c (Client / Storage)<br/>net_connect() không chặn + TLSv1.2+<br/>Gửi OP_AUTH_HANDSHAKE(token, id)"] --> AU2["coord_service.c + auth_config.c<br/>So khớp token bằng CRYPTO_memcmp()<br/>Trả AEGIS_OK hoặc ERR_UNAUTHORIZED"]
    end

    BS2 -->|"Xác thực + Kiểm kê"| AU1
    BL3 -->|"OP_PING / OP_WATCH"| AU1
    AU2 -->|"Cho phép chạy RPC"| BC4
```

---

### 5.2 Luồng Tải Tệp Lên, Nhân Bản RF=2 & Báo Hủy Bộ Nhớ Đệm AFS

**Nói một cách dễ hiểu:** Khi Máy khách A tải tệp lên, A cất một bản sao an toàn vào `pending/` và `local.db`, rồi truyền từng lát cắt 64 KiB lên Coordinator. Coordinator kiểm tra vân tay SHA-256, ghi tệp ra **2 Nút lưu trữ khác nhau**, chốt giao dịch nguyên tử trong `BEGIN IMMEDIATE`, báo `COMMITTED` về A (lúc này A lưu vào `cache/`, tái định căn các bản sửa nối tiếp nếu có, và xóa `pending/<op_id>`), đồng thời đẩy thông báo hủy đệm AFS sang Máy khách B.

#### Sơ Đồ Đường Đi Qua Từng Tệp Mã Nguồn (Luồng Tải Lên)
```mermaid
flowchart LR
    U1["app.js hoặc client_main.c<br/>Người dùng chọn tệp tải lên"] --> U2["ui_http.c (nếu qua Web)<br/>Kiểm tra CSRF X-Aegis-UI: 1<br/>Ghi tạm tệp tối đa 50 MiB"]
    U2 --> U3["offline_queue.c<br/>Cất vào pending/{op_id}<br/>Ghi PENDING vào local.db"]
    U3 -->|"Đánh thức sync_cond"| U4["syncer.c<br/>Khóa flock(sync.lock)<br/>Lấy 1 tác vụ FIFO (IN_FLIGHT)"]
    U4 -->|"net.c + codec.c + crypto_hash.c<br/>OP_UPLOAD_START + luồng 64 KiB"| U5["coord_service.c<br/>Xả luồng vào tmp/<br/>Kiểm tra SHA-256"]
    U5 --> U6["coord_db.c<br/>prepare_upload()<br/>Kiểm tra trùng op_id và base_ver"]
    U6 --> U7["replication.c<br/>repl_write_rf2()<br/>Chọn 2 nút ONLINE khác nhau"]
    U7 -->|"OP_PUT_FILE_START x 2"| U8["storage_main.c + disk.c (S1 và S2)<br/>tmp -> fsync -> SHA-256 -> rename<br/>objects/{file_id}_v{ver}.dat"]
    U8 -->|"ACK 2 nút"| U9["coord_db.c<br/>commit_upload() (BEGIN IMMEDIATE)<br/>Ghi files + replicas + operations"]
    U9 -->|"OP_UPLOAD_RESULT COMMITTED"| U10["syncer.c + cache.c (Máy A)<br/>Lưu cache VALID · Tái định căn<br/>Đánh dấu SYNCED · Xóa pending/{op_id}"]
    U9 -->|"cb_broadcast_event()"| U11["callbacks.c<br/>Đẩy OP_EVENT_PUSH qua luồng riêng<br/>Lọc bỏ Máy A · Ghi vòng 200 sự kiện"]
    U11 -->|"TCP Push"| U12["state.c + cache.c (Máy B)<br/>Nhận EVENT_FILE_UPDATED<br/>Đánh dấu bản đệm INVALIDATED"]
```

#### Sơ Đồ Tuần Tự Chi Tiết (Gắn Tên Tệp Code)
```mermaid
sequenceDiagram
    autonumber
    participant CA as Máy Khách A<br/>(offline_queue.c · syncer.c · cache.c)
    participant CO as Điều Phối<br/>(coord_service.c · coord_db.c · replication.c · callbacks.c)
    participant S1 as Lưu Trữ 1<br/>(storage_main.c · disk.c)
    participant S2 as Lưu Trữ 2<br/>(storage_main.c · disk.c)
    participant CB as Máy Khách B<br/>(state.c · cache.c)

    CA->>CA: [offline_queue.c] Cất vào pending/{op_id} + ghi pending_ops(PENDING) vào local.db
    CA->>CO: [syncer.c -> net.c] TCP/TLS + OP_AUTH_HANDSHAKE(token, "client-a")
    CO-->>CA: [coord_service.c + auth_config.c] OP_AUTH_HANDSHAKE(AEGIS_OK)
    CA->>CO: [syncer.c -> net.c] OP_UPLOAD_START + N gói OP_DATA_CHUNK (64 KiB) + OP_DATA_END
    CO->>CO: [coord_service.c] Nhận trọn luồng vào tmp/upload_{uuid}.tmp và kiểm tra SHA-256
    CO->>CO: [coord_db.c] coord_db_prepare_upload() kiểm tra trùng operation_id và base_version
    CO->>S1: [replication.c] OP_PUT_FILE_START({file_id}_v{ver}) + luồng dữ liệu
    CO->>S2: [replication.c] OP_PUT_FILE_START({file_id}_v{ver}) + luồng dữ liệu
    S1->>S1: [disk.c] tmp/put-XXXXXX -> fsync -> SHA-256 -> rename(objects/{key}.dat) -> fsync thư mục
    S2->>S2: [disk.c] tmp/put-XXXXXX -> fsync -> SHA-256 -> rename(objects/{key}.dat) -> fsync thư mục
    S1-->>CO: [storage_main.c] Xác nhận ACK (SHA-256 65 byte đã khớp)
    S2-->>CO: [storage_main.c] Xác nhận ACK (SHA-256 65 byte đã khớp)
    CO->>CO: [coord_db.c] coord_db_commit_upload() trong BEGIN IMMEDIATE<br/>(kiểm tra lại trùng + base_version -> ghi files + replicas + operations -> COMMIT)
    CO-->>CA: [coord_service.c] OP_UPLOAD_RESULT(OP_STATUS_COMMITTED, thông tin tệp)
    CA->>CA: [syncer.c + cache.c] cache_put_local(VALID) -> tái định căn -> SYNCED -> xóa pending/{op_id}
    CO-->>CB: [callbacks.c] OP_EVENT_PUSH(EVENT_FILE_UPDATED) qua luồng gửi riêng của B
    CB->>CB: [state.c -> cache.c] cache_invalidate_by_id(file_id, new_ver) -> đánh dấu INVALIDATED
```

> **Bảo vệ đua ghi đồng thời:** Nếu hai máy trực tuyến tải đè cùng một tệp vào đúng cùng thời điểm, máy đến sau nhận `AEGIS_ERR_CONFLICT_RETRY` trong `coord_db_commit_upload()` ([coord_db.c](file:///D:/LT/AegisFS/src/coordinator/coord_db.c#L701-L967)) và [coord_service.c](file:///D:/LT/AegisFS/src/coordinator/coord_service.c#L200-L240) tự lặp lại để sao lưu dưới mã UUID xung đột mới.

---

### 5.3 Luồng Tải Tệp Xuống (Đệm Cục Bộ So Với Chuyển Đổi Dự Phòng & Xóa Bản Hỏng Bit-Rot)

**Nói một cách dễ hiểu:** Khi Máy khách B đọc một tệp lúc đang có mạng, [cache.c](file:///D:/LT/AegisFS/src/client/cache.c#L795-L824) kiểm tra trước xem có bản chỉnh sửa mới hơn đang nằm trong `pending_ops` hay không (nếu không bật `--no-cache`), rồi kiểm tra `cache/` xem có bản `VALID` khớp SHA-256 không (**0 RPC**). Nếu cần lấy từ máy chủ, [replication.c](file:///D:/LT/AegisFS/src/coordinator/replication.c#L691-L777) tải từ Storage 1 về tệp tạm kiểm tra SHA-256 trước; nếu Storage 1 quá thời gian chờ hoặc bị hỏng bit, nó tự chuyển sang Storage 2 và gọi `evict_corrupt_replica()` xóa bản hỏng trên Storage 1 để [repair.c](file:///D:/LT/AegisFS/src/coordinator/repair.c) chữa lại sau.

#### Sơ Đồ Đường Đi Qua Từng Tệp Mã Nguồn (Luồng Tải Xuống)
```mermaid
flowchart LR
    D1["app.js hoặc client_main.c<br/>Yêu cầu tải tệp (có hoặc không --no-cache)"] --> D2["ui_http.c (nếu qua Web)<br/>GET /local/download"]
    D2 --> D3["cache.c<br/>cache_read_file()<br/>Kiểm tra pending_ops, local.db và SHA-256"]
    D3 -->|"ONLINE + không --no-cache + (chờ gửi hoặc VALID)<br/>(0 lần gọi mạng)"| D4["cache.c -> ui_http.c / CLI<br/>Chép cục bộ -> TRÚNG ĐỆM"]
    D3 -->|"Chưa đệm / INVALIDATED / --no-cache"| D5["cache.c -> net.c<br/>Gửi OP_DOWNLOAD_FILE"]
    D5 --> D6["coord_service.c + coord_db.c<br/>Lấy expected_sha256 + danh sách nút<br/>Trả OP_DOWNLOAD_META"]
    D6 --> D7["replication.c<br/>repl_read_failover() -> repl_fetch_verified()<br/>Tải về tmp/read-XXXXXX kiểm tra trước"]
    D7 -->|"Thử S1 (OP_GET_FILE)"| D8["storage_main.c (Lưu Trữ 1)<br/>Đọc objects/{key}.dat"]
    D8 -->|"Timeout HOẶC lệch SHA-256 (Bit-Rot)"| D9["replication.c<br/>evict_corrupt_replica() xóa dòng DB + OP_DELETE_FILE S1<br/>Chuyển dự phòng sang Lưu Trữ 2"]
    D9 --> D10["storage_main.c (Lưu Trữ 2)<br/>Trả bản sạch khớp SHA-256"]
    D8 -->|"Khớp SHA-256"| D11["replication.c -> net.c<br/>Truyền luồng sạch về Máy B"]
    D10 --> D11
    D11 --> D12["cache.c -> ui_http.c / CLI<br/>Kiểm tra SHA-256 -> Lưu cache VALID<br/>Trả ĐÃ TẢI TỪ MÁY CHỦ"]
```

#### Sơ Đồ Tuần Tự Chi Tiết (Gắn Tên Tệp Code)
```mermaid
sequenceDiagram
    autonumber
    participant CB as Máy Khách B<br/>(ui_http.c · cache.c)
    participant CO as Điều Phối<br/>(coord_service.c · coord_db.c · replication.c)
    participant S1 as Lưu Trữ 1 (Chính)<br/>(storage_main.c · disk.c)
    participant S2 as Lưu Trữ 2 (Bản Sao 2)<br/>(storage_main.c · disk.c)

    CB->>CB: [cache.c] cache_read_file(tên_tệp, no_cache)
    alt Đang ONLINE và không no_cache và (có bản chờ gửi hoặc đệm VALID khớp SHA-256)
        CB->>CB: [cache.c] copy_file_atomic(cục bộ -> đích) [0 RPC, TRÚNG ĐỆM]
    else Chưa có đệm, bị INVALIDATED, hoặc bật --no-cache
        CB->>CO: [cache.c -> net.c] OP_DOWNLOAD_FILE(tên_tệp)
        CO->>CO: [coord_service.c + coord_db.c] coord_db_get_file() -> kiểm tra sức khỏe khác UNAVAILABLE
        CO-->>CB: [coord_service.c] OP_DOWNLOAD_META(thông tin tệp)
        CO->>S1: [replication.c] OP_GET_FILE({file_id}_v{ver})
        alt Lưu Trữ 1 thành công và khớp SHA-256
            S1-->>CO: [storage_main.c] Truyền luồng -> tmp/read-XXXXXX
        else Lưu Trữ 1 quá thời gian HOẶC lệch SHA-256 (hỏng dữ liệu đĩa)
            Note over CO,S1: [replication.c] Nếu lệch SHA-256 gọi evict_corrupt_replica() xóa dòng DB và gửi OP_DELETE_FILE tới S1
            CO->>S2: [replication.c] Chuyển dự phòng OP_GET_FILE({file_id}_v{ver})
            S2-->>CO: [storage_main.c] Truyền luồng đã xác thực -> tmp/read-XXXXXX
        end
        CO-->>CB: [replication.c -> net.c] Truyền OP_DATA_CHUNK + OP_DATA_END
        CB->>CB: [cache.c] Kiểm tra SHA-256 -> cache_put_local(VALID) -> chép ra đích [ĐÃ TẢI TỪ MÁY CHỦ]
    end
```

---

### 5.4 Luồng Ngoại Tuyến 5 Phút (300 Giây), Khởi Động Lại, Tái Định Căn & Giải Quyết Xung Đột Trên Web

**Nói một cách dễ hiểu:** Cả A và B đều lưu đệm `report.txt v1`. Mạng của A bị cắt 300 giây. Sau 3–5 giây, [state.c](file:///D:/LT/AegisFS/src/client/state.c#L142-L173) chuyển A sang `OFFLINE` và [cache.c](file:///D:/LT/AegisFS/src/client/cache.c#L620-L633) gắn nhãn `STALE_UNVERIFIED`. Ngay cả lúc mất mạng, người dùng vẫn mở xem và sửa tiếp cả các tệp đang chờ gửi trên Web UI ([app.js](file:///D:/LT/AegisFS/src/ui/web/app.js#L279-L360)), còn [offline_queue.c](file:///D:/LT/AegisFS/src/client/offline_queue.c) giữ nguyên dữ liệu qua khởi động lại. Trong lúc đó, B chốt `report.txt v2`. Khi A có mạng lại sau 300 giây:
1. [state.c](file:///D:/LT/AegisFS/src/client/state.c#L195-L272) gọi `state_poll_versions_once()`, tự động đổi lại nhãn **`VALID`** cho các tệp `STALE_UNVERIFIED` không đổi trên máy chủ và đánh dấu `INVALIDATED` các tệp đã thay đổi.
2. [syncer.c](file:///D:/LT/AegisFS/src/client/syncer.c#L830-L953) giữ khóa `flock(sync.lock)` gửi lần lượt từng tác vụ FIFO: `report.txt` gặp xung đột (`base_ver 1 != cur_ver 2`), Coordinator giữ `v2` của B và lưu bản của A thành `report.conflict-client-a-{ts}.txt`. Hàm `syncer_rebase_followups()` ([syncer.c](file:///D:/LT/AegisFS/src/client/syncer.c#L781-L828)) tự tái định căn `base_version` cho các bản sửa nối tiếp để tránh xung đột giả.
3. Trên Web UI, **Hộp thoại Giải Quyết Xung Đột (`#resolve-modal`)** ([app.js](file:///D:/LT/AegisFS/src/ui/web/app.js#L1435-L1623)) hiển thị 2 cột so sánh bản Máy chủ và bản Xung đột kèm 3 nút: giữ bản máy chủ, giữ bản của tôi, hoặc lưu bản tự gộp.

#### Sơ Đồ Đường Đi Qua Từng Tệp Mã Nguồn (Ngoại Tuyến, Tái Định Căn & Xung Đột)
```mermaid
flowchart LR
    O1["state.c (OP_PING mỗi 3s)<br/>net_connect() hết hạn 2000 ms<br/>state_set_online(false)"] --> O2["cache.c<br/>Đánh dấu toàn bộ cache:<br/>STALE_UNVERIFIED"]
    O2 --> O3["ui_http.c + app.js / client_main.c<br/>Mở và sửa tiếp tệp đệm/chờ gửi lúc mất mạng<br/>Xếp hàng các bản sửa nối tiếp"]
    O3 --> O4["offline_queue.c<br/>Lưu bền vững pending/{op_id}<br/>và pending_ops (PENDING) qua khởi động lại"]
    O4 -->|"Có mạng lại (t >= 300s)<br/>state.c đánh thức sync_cond"| O5["syncer.c<br/>flock(sync.lock) -> recover_inflight()<br/>+ state.c xác thực lại đệm không đổi"]
    O5 -->|"Gửi report.txt (base_ver=1)"| O6["coord_service.c + coord_db.c<br/>Thấy cur_ver=2 khác base_ver=1<br/>Sinh tên report.conflict-client-a-{ts}.txt"]
    O6 --> O7["replication.c + storage_main.c + disk.c<br/>Lưu bản xung đột lên 2 Nút Lưu Trữ<br/>Chốt OP_STATUS_CONFLICT trong SQLite"]
    O7 -->|"OP_UPLOAD_RESULT CONFLICT"| O8["syncer.c + cache.c<br/>Lưu đệm xung đột · Kéo bản v2<br/>Tái định căn nối tiếp · Xóa pending/{op_id}"]
    O8 --> O9["ui_http.c -> app.js<br/>Mở hộp thoại so sánh 2 cột<br/>Giữ máy chủ / Giữ của tôi / Lưu gộp"]
```

#### Sơ Đồ Tuần Tự Chi Tiết (Gắn Tên Tệp Code)
```mermaid
sequenceDiagram
    autonumber
    participant CA as Máy Khách A (Mất Mạng 300s)<br/>(state.c · cache.c · offline_queue.c · syncer.c)
    participant CO as Điều Phối<br/>(coord_service.c · coord_db.c · replication.c)
    participant CB as Máy Khách B (Trực Tuyến)<br/>(syncer.c · cache.c)

    Note over CA,CB: Cả hai máy đã lưu đệm report.txt v1
    Note over CA: Cắt mạng thật (ngắt cầu Docker hoặc tắt Wi-Fi)
    loop [state.c] Luồng state_ping_thread lặp mỗi 3 giây
        CA->>CO: [state.c -> net.c] OP_PING (giới hạn chờ 2000 ms)
        CO--xCA: Lỗi kết nối hoặc hết hạn chờ
        CA->>CA: [state.c -> cache.c] state_set_online(false) -> gắn STALE_UNVERIFIED
    end
    Note over CA: [cache.c + app.js] Xem/sửa tệp đệm và tệp chờ gửi (STALE_UNVERIFIED)<br/>Tệp chưa đệm trả lỗi ERR_UNAVAILABLE_OFFLINE
    Note over CA: [offline_queue.c] Sửa report.txt (base_ver=1) + Tạo offline_notes.txt (base_ver=0)<br/>Cất bền vững trong pending/{op_id} và local.db (PENDING)
    Note over CA: [client_main.c] Khởi động lại Máy Khách A -> pending/ và local.db vẫn nguyên vẹn
    CB->>CO: [syncer.c -> coord_db.c] Tải lên report.txt (base_ver=1) -> Chốt phiên bản v2
    Note over CA: Sau 300 giây -> Kết nối mạng trở lại
    CA->>CO: [state.c] OP_PING -> AEGIS_OK -> state_set_online(true) -> đánh thức sync_cond
    par Đối Soát, Xác Thực Lại Đệm & Đăng Ký Callback
        CA->>CO: [state.c] state_poll_versions_once() (VALID nếu giữ nguyên, else INVALIDATED) + OP_WATCH_EVENTS
    and Phát Lại Hàng Đợi FIFO & Tái Định Căn Nối Tiếp
        CA->>CO: [syncer.c] Khóa sync.lock -> recover_inflight() -> gửi tác vụ 1 (report.txt, base_ver=1)
        CO->>CO: [coord_db.c] BEGIN IMMEDIATE thấy base_ver(1) khác cur_ver(2) -> OP_STATUS_CONFLICT<br/>Giữ report.txt v2 và lưu dữ liệu của A thành report.conflict-client-a-{ts}.txt
        CO-->>CA: [coord_service.c] OP_UPLOAD_RESULT(CONFLICT, tệp chính v2, tệp xung đột)
        CA->>CA: [syncer.c + cache.c] Lưu xung đột + Kéo report.txt v2 + Tái định căn nối tiếp<br/>Đánh dấu CONFLICT + conflict_note -> xóa pending/{op_id_1}
        CA->>CO: [syncer.c] Lấy tác vụ 2 (offline_notes.txt, base_ver=0)
        CO-->>CA: [coord_service.c] OP_UPLOAD_RESULT(COMMITTED, offline_notes.txt v1)
        CA->>CA: [syncer.c + cache.c] cache_put_local(v1) -> đánh dấu SYNCED -> xóa pending/{op_id_2}
    end
```

---

### 5.5 Luồng Nhịp Tim, Sập Nút Lưu Trữ, Kiểm Kê Khi Quay Lại & Tự Phục Hồi RF=2

**Nói một cách dễ hiểu:** Cứ mỗi 3 giây, cả 3 Nút lưu trữ chạy `send_heartbeats()` trong [storage_main.c](file:///D:/LT/AegisFS/src/storage/storage_main.c#L428-L447) gửi `OP_STORAGE_HB` lên Coordinator. Khi một nút mới bật lại sau sự cố, nó gửi danh sách kiểm kê đĩa trước để [repair.c](file:///D:/LT/AegisFS/src/coordinator/repair.c#L50-L349) xóa bản ghi ma (nếu đĩa trống) hoặc trả về danh sách bản sao cũ thừa để [disk.c](file:///D:/LT/AegisFS/src/storage/disk.c#L318-L321) cắt tỉa an toàn theo epoch. Nếu 1 nút mất nhịp tim quá `10.000 ms`, `coord_repair_thread` đánh dấu `OFFLINE`, đổi tệp sang `DEGRADED`, nhờ [replication.c](file:///D:/LT/AegisFS/src/coordinator/replication.c) chép bù sang nút thứ 3, cập nhật `HEALTHY` và phát `EVENT_REPAIR_DONE`.

```mermaid
flowchart LR
    subgraph NormalHB["Nhánh 1: Nhịp Tim Bình Thường & Kiểm Kê Khi Quay Lại"]
        R1["storage_main.c + disk.c<br/>Quét đĩa khởi động (32.759 khóa/lô)<br/>+ Gửi OP_STORAGE_HB mỗi 3s"] --> R2["coord_service.c -> repair.c<br/>repair_handle_heartbeat()<br/>Đối soát ngược xóa bản ghi ma"]
        R2 --> R3["replication.c<br/>repl_snapshot_active_keys()<br/>Bảo vệ tệp đang ghi dở"]
        R3 --> R4["coord_db.c -> repair.c<br/>Cập nhật ONLINE · Chọn bản thừa an toàn<br/>Trả OP_STORAGE_HB_RESP"]
        R4 --> R5["storage_main.c -> disk.c<br/>disk_prune_object()<br/>Cắt tỉa an toàn theo publish_epoch"]
    end

    subgraph CrashHeal["Nhánh 2: Sập Nút Lưu Trữ (Mất 3 Nhịp Tim) & Tự Phục Hồi RF=2"]
        H1["repair.c (coord_repair_thread)<br/>Quét mỗi 3s: thấy storage-2 quá 10.000 ms"] --> H2["coord_db.c + callbacks.c<br/>Đánh dấu storage-2 OFFLINE<br/>Chuyển tệp sang DEGRADED · Ghi NODE_OFFLINE"]
        H2 --> H3["repair.c -> replication.c<br/>repl_fetch_verified() đọc từ storage-1<br/>Kiểm tra khớp SHA-256 vào tmp/"]
        H3 --> H4["replication.c -> storage_main.c + disk.c<br/>repl_put_node() ghi sang storage-3 dự phòng<br/>tmp -> fsync -> SHA-256 -> rename"]
        H4 --> H5["repair.c -> coord_db.c<br/>publish_repair() (BEGIN IMMEDIATE)<br/>Ghi bản sao storage-3 · Đổi lại HEALTHY"]
        H5 --> H6["callbacks.c -> api_status.c -> app.js<br/>Ghi EVENT_REPAIR_DONE<br/>Ma trận RF=2 chuyển lại xanh 2/2"]
    end
```

---

### 5.6 Luồng Giám Sát Thời Gian Thực & Hỏi Song Song Trên Giao Diện Web

**Nói một cách dễ hiểu:** Giao diện thuần không CDN ([app.js](file:///D:/LT/AegisFS/src/ui/web/app.js)) hỗ trợ truy cập trực tiếp từng thẻ (`#files`, `#sync`, `#cluster`), sắp xếp tệp mới nhất lên đầu, mở/sửa tệp chờ gửi khi mất mạng và hộp thoại giải quyết xung đột. Cứ mỗi 2 giây nó hỏi song song **2 đầu API**: [ui_http.c](file:///D:/LT/AegisFS/src/ui/ui_http.c) trên `:8081` (luôn sống 100% lúc ngoại tuyến) và [api_status.c](file:///D:/LT/AegisFS/src/coordinator/api_status.c) trên `:8080` (SQLite JSON1 chỉ đọc + vòng đệm 200 sự kiện).

```mermaid
flowchart LR
    W1["index.html + styles.css + app.js<br/>Hỏi song song 2s · Thẻ URL: files / sync / cluster<br/>(0 CDN ngoài -> Chạy 100% lúc mất Wi-Fi)"] -->|"Nhánh A: Luôn sống khi OFFLINE<br/>GET /local/status · files · queue"| W2["ui_http.c (:8081)<br/>Chính sách Cùng Nguồn (Same-Origin)<br/>Trả JSON từ chính máy khách"]
    W2 --> W3["state.c + cache.c + offline_queue.c<br/>Đọc ONLINE/OFFLINE + Biểu đồ OP_PING<br/>Đọc local.db (cached_files, pending_ops)"]
    W1 -.->|"Nhánh B: Khi có mạng + Bearer Token<br/>GET /api/status · files · nodes · events"| W4["api_status.c (:8080)<br/>Xác thực Bearer Token hằng thời gian<br/>Truy vấn SQLite JSON1 chỉ đọc"]
    W4 --> W5["coordinator.db (chỉ đọc) + callbacks.c<br/>Đọc 4 bảng không khóa luồng ghi<br/>Lấy 200 sự kiện từ cb_events_json_snapshot()"]
    W3 --> W6["app.js cập nhật Bảng Cục Bộ:<br/>Sắp mới nhất lên đầu · Sửa tệp chờ<br/>Hộp thoại gộp xung đột 2 cột"]
    W5 --> W7["app.js cập nhật Bảng Toàn Cụm:<br/>Sơ đồ cụm SVG · Ma trận 3 nút RF=2<br/>Nhật ký sự kiện thời gian thực"]
```

---

## 6. Demo Hoạt Động Như Thế Nào, Giải Thích Giao Diện & Cách Nhìn Thấy RPC?

AegisFS 2.0 hỗ trợ **hai môi trường trình diễn và kiểm chứng hoàn chỉnh**: **Phòng thí nghiệm Docker 6 container tại chỗ** và **Trình diễn nhiều laptop trên đám mây AWS EC2**.

### 6.0 Giới Thiệu Giao Diện Từng Màn Hình & Cách Chứng Minh RPC Trực Tiếp *(Trình Bày Trước Khi Demo!)*

Theo đúng góp ý thuyết trình ([`docs/09-presentation-and-demo.md`](file:///D:/LT/AegisFS/docs/09-presentation-and-demo.md)), trước khi bấm demo phải giới thiệu rõ từng màn hình, từng khối giao diện đang đọc dữ liệu gì và thỏa mãn yêu cầu nào của đề bài:

| Màn Hình / Khối Giao Diện | Hiển Thị Gì & Lấy Dữ Liệu Từ Tệp Nào | Thỏa Mãn Yêu Cầu Nào Của Đề Bài / AFS |
| :--- | :--- | :--- |
| **Thanh Trái (`VENUS AGENT` + Thẻ + `Coordinator API`)** | Hiện `client_id`, nhãn `ONLINE`/`OFFLINE`, **biểu đồ 24 cột `OP_PING HEARTBEAT`** (`/local/status` ← `state.c`), 3 thẻ chuyển màn hình (`#files`, `#sync`, `#cluster`), và cài đặt API `:8080`. | Chứng minh **dò mất mạng bằng RPC thật** (không có nút tắt mạng giả) + tách biệt trạng thái máy khách với cụm. |
| **Thanh Công Cụ Phía Trên** | Ô lọc nhanh (`/`), nút `Live 2s`, `Refresh` (`R`), chuyển Sáng/Tối, và nút **`Upload File`** (`U`) hỗ trợ tải tệp từ đĩa (`<= 50 MiB`) hoặc tạo/sửa văn bản UTF-8. | Điểm khởi đầu luồng **tải lên / chỉnh sửa** theo ngữ nghĩa phiên *close-to-open*. |
| **Màn Hình 1 — `Files & Cache`** (`#panel-files`) | **4 thẻ chỉ số** (`LOCAL VENUS CACHE`, `VALID CACHE`, `STALE/INVALIDATED`, `SHARED NAMESPACE`) + bảng **Local Venus Cache** (`local.db`/`cache/`, mở/tải/sửa cả khi mất mạng) + bảng **Shared Cluster Namespace** (`/api/files`). | Chứng minh **chia sẻ giữa `>= 2` máy khách**, **lưu đệm toàn tệp AFS (`0 RPC`)** và đọc ngoại tuyến `STALE_UNVERIFIED`. |
| **Màn Hình 2 — `Sync Center`** (`#panel-sync`) | **4 thẻ chỉ số** (`CONNECTION STATE`, `PENDING`, `COMMITTED`, `CONFLICTS PRESERVED`) + **Trình Soi Xung Đột** + **Hộp thoại gộp xung đột 2 cột (`#resolve-modal`)** + bảng **Hàng đợi ngoại tuyến (`pending_ops`)**. | Chứng minh **sống sót mất mạng 5 phút (300s) qua khởi động lại**, đồng bộ FIFO, chống trùng `operation_id` và **không mất dữ liệu khi xung đột**. |
| **Màn Hình 3 — `Cluster & Replicas`** (`#panel-cluster`) | **4 thẻ sức khỏe cụm** + **Sơ đồ cụm SVG động** + **Ma trận Bản sao `RF=2`** (`s1`/`s2`/`s3`) + **Lưới Nút Lưu Trữ** (nhịp tim 3s) + **Luồng Sự Kiện 200 Mục** (`/api/events`). | Chứng minh kiến trúc **Vice/Venus + 3 Nút Lưu Trữ**, nhân bản `RF=2`, phát hiện sập nút và **tự phục hồi**. |

#### Làm Sao Để Hội Đồng Nhìn Thấy Rõ Giao Tiếp RPC Khi Demo?
1. **Mở Cửa Sổ Terminal Nhật Ký Cạnh Trình Duyệt:** Chạy `docker compose -f deploy/docker-compose.yml logs -f coordinator storage-1 client-a` để thấy trực tiếp từng lệnh RPC khi thao tác (`OP_PING` timeout, `OP_UPLOAD_START`, `OP_PUT_FILE_START` xuống 2 Storage, `OP_EVENT_PUSH` hủy đệm, `OP_STORAGE_HB`).
2. **Chỉ Trực Tiếp Trên Giao Diện Web:** Biểu đồ `OP_PING HEARTBEAT` nhấp nháy mỗi 3 giây ở thanh trái, nhật ký sự kiện trên Màn Hình 3, và header phản hồi `X-Aegis-Source: CACHE_HIT` (`0 RPC`) so với `DOWNLOADED` (gọi RPC qua Coordinator & Storage).
3. **Qua Dòng Lệnh & Kiểm Thử:** Chạy `aegis-client status` / `upload` / `download` và `make test-common` để chứng minh khung nhị phân 32 byte (`AEGS`) cùng kiểm tra CRC32 hoạt động ở tầng mạng C11.

### 6.1 Chế Độ A — Phòng Thí Nghiệm Sự Cố Docker 6 Container Tại Chỗ (Kịch Bản 1–5)
Chạy `make docker-up` (Máy khách A `:8081`, Máy khách B `:8082`, API điều phối `:8080/api/status`), hoặc chạy bộ kiểm thử tự động `make test-e2e` (ngắt mạng thật `300s`) / `make test-e2e-fast` (kiểm tra nhanh `15s`):
- **Kịch bản 1 (2 Máy Khách Chia Sẻ & Đo Bộ Nhớ Đệm):** A tải lên tệp nhị phân ngẫu nhiên 20 MiB (`demo20m.bin`) → B tải lạnh qua Coordinator/Storage, rồi tải ấm từ `cache/` (`0 RPC`) → SHA-256 trùng khớp 100% và đo chênh lệch `Cold ms` so với `WarmCache ms`.
- **Kịch bản 2 (Mất Mạng Thật 300 Giây & Độ Bền Khởi Động Lại):** `docker network disconnect aegisfs_net client-a`. Sau 3–5 giây, `OP_PING` lỗi thật nên A chuyển `OFFLINE` (giao diện `:8081` vẫn chạy bình thường nhờ cầu `aegisfs_host_ui`). A đọc `report.txt` (`STALE_UNVERIFIED`), xếp hàng bản sửa + `offline_notes.txt`, và khởi động lại `client-a` mà hàng đợi `PENDING` vẫn còn nguyên.
- **Kịch bản 3 (Tự Đồng Bộ & Bảo Toàn Xung Đột):** Lúc A mất mạng, B chốt `report.txt v2`. Tại `t >= 300s`, chạy `docker network connect aegisfs_net client-a`. A bật `ONLINE`, đồng bộ `offline_notes.txt` sang B, giữ nguyên `v2`, và tạo `report.conflict-client-a-<ts>.txt`.
- **Kịch bản 4 (Đánh Sập Nút Lưu Trữ & Tự Phục Hồi `RF = 2`):** `docker compose -f deploy/docker-compose.yml kill storage-2`. B tải `--no-cache` vẫn thành công ngay qua chuyển đổi dự phòng. Sau ~10 giây `storage-2` chuyển `OFFLINE`, và `coord_repair_thread` sao chép bù sang `storage-3` (`degraded_files: 0`).
- **Kịch bản 5 (Khởi Động Lại Coordinator & Chống Ghi Trùng):** `docker compose -f deploy/docker-compose.yml restart coordinator` — SQLite WAL giữ nguyên toàn bộ metadata & con trỏ bản sao; gửi lại trùng `operation_id` trả `OP_STATUS_DEDUP`.

### 6.2 Chế Độ B — Trình Diễn Nhiều Laptop Trên Đám Mây AWS EC2 (Kịch Bản 6)
Sử dụng các kịch bản triển khai [`deploy/aws/ec2-setup.sh`](file:///D:/LT/AegisFS/deploy/aws/ec2-setup.sh), [`deploy/aws/gen-tls.sh`](file:///D:/LT/AegisFS/deploy/aws/gen-tls.sh) và [`deploy/aws/vpc-security-groups.md`](file:///D:/LT/AegisFS/deploy/aws/vpc-security-groups.md):
- **Mô hình khuyến nghị (Multi-EC2 tại `ap-southeast-1a`, Singapore):** `1x t3.micro`/`t4g.nano` Coordinator (`aegisfs-coord-sg`, mở `:9000` TLS RPC + `:8080` HTTPS) + `3x` máy chủ Storage (`aegisfs-storage-sg`, `:9101–9103` chỉ nhận kết nối nội bộ từ `aegisfs-coord-sg`), chi phí ~`$0.00–$0.20` mỗi buổi bảo vệ (miễn phí lưu lượng nội bộ cùng AZ, không cần NAT Gateway). Mô hình tiết kiệm chạy cả cụm trên 1 EC2 qua Docker.
- **Kịch bản bảo vệ 3 phút ([`docs/09-presentation-and-demo.md`](file:///D:/LT/AegisFS/docs/09-presentation-and-demo.md)):**
  1. **Chia sẻ qua TLS & Đọc đệm:** Laptop A (`http://localhost:8081`) tải tệp lên Singapore qua TLSv1.2+ + Token → Laptop B tải lạnh rồi tải ấm từ `cache/` (`0 RPC`).
  2. **Tắt Wi-Fi thật + Xung đột + Gộp trên Web:** Laptop A tắt Wi-Fi vật lý (`<= 5s` chuyển `OFFLINE`, Web UI vẫn mở được), xem/sửa tệp chờ gửi (`PENDING`), trong khi Laptop B nâng `v2`; bật Wi-Fi lại → đồng bộ FIFO giữ đủ `v2` lẫn `.conflict-*`, rồi giải quyết trực tiếp trên hộp thoại `#resolve-modal`.
  3. **Tắt máy chủ AWS Storage thật & Tự phục hồi:** Chọn 1 nút Storage EC2 đang giữ bản sao rồi bấm Stop trên AWS Console → Laptop B tải `--no-cache` không lỗi nhờ chuyển đổi dự phòng → sau ~10–14 giây Coordinator phát hiện `OFFLINE` và tự chép bù sang EC2 dự phòng thứ 3. **Dọn dẹp:** Terminate (xóa hẳn) tất cả EC2 ngay sau buổi bảo vệ.

### 6.3 Ý Nghĩa Của Bộ Demo Này
1. **100% Thật, Không Giả Lập:** Mọi sự cố ngắt mạng, khởi động lại và tắt EC2 đều thật; trạng thái `ONLINE`/`OFFLINE` phản ánh đúng gói `OP_PING`.
2. **Trực Quan Hóa Giao Thức Phân Tán:** Hội đồng quan sát trực tiếp biểu đồ `OP_PING`, nhãn `STALE_UNVERIFIED`, hàng đợi FIFO, bảo toàn xung đột và ma trận tự phục hồi `RF = 2`.
3. **Chứng Minh Chịu Lỗi Cấp Máy Chủ Đám Mây:** Dừng một máy chủ EC2 tại Singapore qua mạng WAN mã hóa TLS chứng minh độ sẵn sàng ở cấp hạ tầng thực tế.

---

# Phần III — Bản Đồ Dự Án & Cách Các Tệp Mã Nguồn Kết Nối Với Nhau

## 7. Cấu Trúc Thư Mục Toàn Bộ Dự Án

```text
AegisFS/                                     # Thư mục gốc dự án (21.504 dòng trong include + src + deploy + tests)
├── AGENTS.md                                # Quy tắc bắt buộc cho lập trình viên/AI & trạng thái chuẩn dự án
├── Makefile                                 # [TV7] Biên dịch C11 (-Werror), ASan/UBSan, 7 bộ test đơn vị, Docker, E2E (187 dòng)
├── README.md                                # Giới thiệu nhanh, tổng quan kiến trúc và tóm tắt 6 kịch bản (124 dòng)
├── TODO.md                                  # Đề bài yêu cầu ban đầu của môn Hệ Thống Phân Tán USTH (13 dòng)
├── DOC.md / DOC_VN.md                       # Tài liệu hướng dẫn & phân tích kỹ thuật song ngữ Anh / Việt
├── AegisFS-2.docx                           # Tài liệu đặc tả thiết kế ban đầu của nhóm
├── .agents/skills/aegisfs-code-standard/
│   └── SKILL.md                             # Bộ chuẩn kỹ thuật duy nhất cho C11, SQLite, thứ tự khóa và an toàn bộ nhớ
├── include/                                 # [ĐÓNG BĂNG NGÀY 1] Các tệp tiêu đề hợp đồng chung (606 dòng)
│   ├── aegis_types.h                        # [TV1] Hằng số, mã lỗi aegis_err_t, enum trạng thái, aegis_file_meta_t (64 dòng)
│   ├── aegis_proto.h                        # [TV1] Tiêu đề 32 byte (_Static_assert), 17 mã lệnh RPC, struct gói tin (102 dòng)
│   ├── aegis_common.h                       # [TV1] aegis_conn_t, aegis_config_t, giao diện thư viện dùng chung (95 dòng)
│   ├── aegis_coord_internal.h               # [TV2/3/6] coord_ctx_t, thứ tự khóa, hàm đổi byte mạng, hook Coord (195 dòng)
│   └── aegis_client_internal.h              # [TV4/5/7] client_ctx_t, thứ tự khóa, hàm đổi byte mạng, hook Client (150 dòng)
├── src/
│   ├── common/                              # [TV1] Thư viện tĩnh -> build/libaegis_common.a (1.188 dòng)
│   │   ├── log.c                            # Ghi nhật ký stderr mốc mili-giây an toàn đa luồng (66 dòng)
│   │   ├── crypto_hash.c                    # IEEE CRC32, OpenSSL EVP SHA-256 theo luồng, UUID v4 (156 dòng)
│   │   ├── codec.c                          # Chuyển đổi thứ tự byte 64-bit & đóng/mở gói tiêu đề 32 byte (89 dòng)
│   │   ├── auth_config.c                    # Đọc env, kiểm tra token hằng thời gian CRYPTO_memcmp, chặn ../ (104 dòng)
│   │   ├── threadpool.c                     # Nhóm luồng pthread hàng đợi vòng giới hạn dung lượng (173 dòng)
│   │   └── net.c                            # Kết nối không chặn, TLSv1.2+ (thoát vòng timeout), khung & luồng 64 KiB (600 dòng)
│   ├── coordinator/                         # Điều phối Vice -> bin/aegis-coordinator (4.603 dòng)
│   │   ├── coord_main.c                     # [TV2] Khởi tạo, bắt tín hiệu dừng, vòng lặp 32 luồng xử lý kết nối (330 dòng)
│   │   ├── coord_db.c                       # [TV2] Lược đồ SQLite WAL, BEGIN IMMEDIATE, chống trùng, tạo tên xung đột (1.408 dòng)
│   │   ├── coord_service.c                  # [TV2] Bộ định tuyến RPC, thử lại đua tải lên, TCP keepalive watch, HB (485 dòng)
│   │   ├── callbacks.c                      # [TV3] CallbackHub, luồng gửi riêng từng máy, vòng đệm 200 sự kiện (671 dòng)
│   │   ├── api_status.c                     # [TV3] API HTTP/HTTPS JSON1 chỉ đọc (:8080) (372 dòng)
│   │   ├── replication.c                    # [TV6] Ghi song song RF=2, đọc chuyển đổi dự phòng, loại bỏ hỏng bit (777 dòng)
│   │   └── repair.c                         # [TV6] Đối soát nhịp tim & cắt tỉa, OFFLINE sau 10s, tự phục hồi RF=2 (560 dòng)
│   ├── storage/                             # Nút lưu trữ Storage -> bin/aegis-storage (870 dòng)
│   │   ├── disk.c                           # [TV6] Kiểm tra khóa UUID_vN, đổi tên nguyên tử, vòng epoch cắt tỉa (321 dòng)
│   │   └── storage_main.c                   # [TV6] Máy chủ RPC 8 luồng, quét kiểm kê khởi động, nhịp tim phân trang (549 dòng)
│   ├── client/                              # Trợ lý máy khách Venus -> bin/aegis-client (3.472 dòng)
│   │   ├── cache.c                          # [TV4] local.db cached_files, đọc chính bản chờ gửi, xác thực SHA-256 (862 dòng)
│   │   ├── state.c                          # [TV4] Máy trạng thái OP_PING 3s, OP_WATCH_EVENTS, hỏi 5s & xác thực lại đệm (367 dòng)
│   │   ├── offline_queue.c                  # [TV5] Cất tệp an toàn pending/<op_id> + bảng pending_ops SQLite (785 dòng)
│   │   ├── syncer.c                         # [TV5] Khóa flock(), FIFO, tái định căn nối tiếp, xóa sau khi chốt (1.013 dòng)
│   │   └── client_main.c                    # [TV5] CLI (upload/download/ls/status/sync/daemon) & 4 luồng nền (445 dòng)
│   └── ui/                                  # [TV7] Giao diện Web cục bộ & cầu nối HTTP (5.343 dòng)
│       ├── ui_http.c                        # Máy chủ HTTP/1.1 bằng C (:8081), /local/* JSON, truyền luồng tệp (1.195 dòng)
│       └── web/                             # Tài nguyên giao diện 100% không dùng CDN
│           ├── index.html                   # 3 thẻ + Tải lên/Sửa + Hộp thoại giải quyết xung đột + biểu đồ OP_PING (642 dòng)
│           ├── app.js                       # Hỏi 2s, URL hash, xem/sửa ngoại tuyến, SVG, ma trận RF=2, gộp xung đột (1.850 dòng)
│           └── styles.css                   # Hai chủ đề Sáng (Swiss Technical Light) & Tối (Oxide Obsidian Dark) (1.656 dòng)
├── deploy/                                  # [TV7] Phòng thí nghiệm Docker & Triển khai AWS EC2 (613 dòng)
│   ├── Dockerfile.coord                     # Đóng gói đa tầng Debian-slim -> aegis-coordinator (43 dòng)
│   ├── Dockerfile.storage                   # Đóng gói đa tầng Debian-slim -> aegis-storage (42 dòng)
│   ├── Dockerfile.client                    # Đóng gói đa tầng Debian-slim -> aegis-client + /app/web (48 dòng)
│   ├── docker-compose.yml                   # 6 container, 6 volume, 2 cầu mạng (aegisfs_host_ui + aegisfs_net) (185 dòng)
│   └── aws/
│       ├── ec2-setup.sh                     # Cài đặt tự động AWS EC2 (--mode single|coordinator|storage, Let's Encrypt) (154 dòng)
│       ├── gen-tls.sh                       # Sinh CA gốc 2048-bit & chứng chỉ SAN máy chủ tự ký (68 dòng)
│       └── vpc-security-groups.md           # Quy tắc VPC SG (aegisfs-coord-sg / aegisfs-storage-sg) & FinOps (73 dòng)
├── tests/                                   # Kiểm thử đơn vị (ASan/UBSan) & Kiểm thử sự cố E2E (4.809 dòng)
│   ├── unit/
│   │   ├── test_common.c                    # [TV1] Đóng gói khung, CRC32, SHA-256, UUID, xác thực, pool, luồng TCP (233 dòng)
│   │   ├── test_coord_db.c                  # [TV2] WAL, chống trùng, xung đột, khởi động lại DB, RPC nội bộ (732 dòng)
│   │   ├── test_callbacks.c                 # [TV3] Đẩy sự kiện, lọc nguồn gửi, vòng 200 sự kiện, HTTP :8080 (312 dòng)
│   │   ├── test_cache.c                     # [TV4] Đệm ấm/lạnh, phát hiện sửa đĩa, ngoại tuyến, giả lập RPC (414 dòng)
│   │   ├── test_sync.c                      # [TV5] Độ bền hàng đợi, FIFO, backoff, RPC, phân tích CLI (1.831 dòng)
│   │   ├── test_storage_repair.c            # [TV6] Kiểm tra khóa & cắt tỉa epoch, hoàn tác RF=2, bit-rot, tự phục hồi (752 dòng)
│   │   └── test_ui_http.c                   # [TV7] /local/*, chặn ../etc/passwd, CSRF 403, tải xuống ngoại tuyến (273 dòng)
│   └── e2e/
│       └── run_e2e.sh                       # [TV7] Bộ kiểm thử sự cố tự động Docker cho Kịch bản 1–5 (262 dòng)
└── docs/                                    # Bộ tài liệu đặc tả & hướng dẫn công việc 7 thành viên
    ├── README.md                            # Trung tâm tra cứu tài liệu thiết kế (41 dòng)
    ├── 01-overview.md .. 09-presentation-and-demo.md
    └── tasks/person-1-rpc-contracts.md .. person-7-ui-cloud-qa.md
```

---

## 8. Các Tệp Mã Nguồn Kết Nối & Phối Hợp Hoạt Động Ra Sao?

### 8.1 Sơ Đồ Liên Kết Khi Biên Dịch

```mermaid
flowchart LR
    H1["include/aegis_{types,proto,common}.h"] --> LIB["build/libaegis_common.a<br/>(log, crypto_hash, codec, auth_config, threadpool, net)"]
    H2["include/aegis_coord_internal.h"] --> COORD["bin/aegis-coordinator<br/>(coord_main + coord_db + coord_service +<br/>callbacks + api_status + replication + repair)"]
    H3["include/aegis_client_internal.h"] --> CLIENT["bin/aegis-client<br/>(client_main + cache + state +<br/>offline_queue + syncer + ui_http)"]
    LIB --> COORD
    LIB --> STORAGE["bin/aegis-storage<br/>(storage_main + disk)"]
    LIB --> CLIENT
    H1 --> STORAGE
```

### 8.2 Ma Trận Phối Hợp Giữa Các Mô-Đun Khi Chạy

| Mô-Đun Gọi | Gọi Tới | Cơ Chế Kết Nối | Mục Đích Phối Hợp |
| :--- | :--- | :--- | :--- |
| `coord_main.c` | `coord_db.c`, `callbacks.c`, `api_status.c`, `repair.c`, `coord_service.c` | Gọi hàm C trực tiếp + `pthread_create` + `pool_submit` | Khởi động DB, luồng HTTP, luồng Tự phục hồi, CallbackHub và giao socket cho 32 luồng xử lý. |
| `coord_service.c` | `coord_db.c`, `replication.c`, `callbacks.c`, `repair.c` | Gọi hàm C trực tiếp qua `coord_ctx_t` | Định tuyến RPC: chuẩn bị/chốt tải lên, gọi `repl_write_rf2`/`repl_read_failover`, phát `cb_broadcast_event`, chuyển `OP_STORAGE_HB`, giữ `OP_WATCH_EVENTS` kèm TCP keepalive. |
| `replication.c` | `coord_db.c`, `storage_main.c` (qua TCP) | Gọi DB trực tiếp + TCP RPC (`OP_PUT_FILE_START`, `OP_GET_FILE`, `OP_DELETE_FILE`) | Ghi 2 nút, đọc chuyển đổi dự phòng, loại bỏ bản sao hỏng bit và chụp danh sách khóa bận cho `repair.c`. |
| `repair.c` | `coord_db.c`, `replication.c`, `callbacks.c` | Gọi hàm C trực tiếp + TCP RPC (qua `repl_*`) | Đối soát khi đĩa trống quay lại, cắt tỉa bản thừa an toàn, đánh dấu `OFFLINE` ở 10s, phục hồi `FILE_DEGRADED` về `RF=2`, phát sự kiện. |
| `api_status.c` | `coordinator.db` (chỉ đọc), `callbacks.c` | Truy vấn SQLite JSON1 + `cb_events_json_snapshot()` | Phục vụ `/api/status`, `/api/files`, `/api/nodes`, `/api/events` không làm chậm giao dịch ghi. |
| `storage_main.c` | `disk.c`, `coord_service.c` (qua TCP) | Gọi hàm C trực tiếp + TCP RPC (`OP_STORAGE_HB`) | Phục vụ `PUT`/`GET`/`DELETE` bằng nhóm 8 luồng và gửi nhịp tim 3s + kiểm kê khởi động. |
| `client_main.c` | `cache.c`, `state.c`, `offline_queue.c`, `syncer.c`, `ui_http.c` | Gọi hàm C trực tiếp + 4 luồng nền + `flock(sync.lock)` | Chạy lệnh CLI đơn lẻ hoặc chế độ `daemon` kết nối cả 4 phân hệ máy khách. |
| `state.c` | `cache.c`, `syncer.c` (`sync_cond`), `coord_service.c` (TCP) | `OP_PING`, `OP_WATCH_EVENTS`, `OP_GET_VERSION` + `pthread_cond_broadcast` | Dò `ONLINE`/`OFFLINE` thật, gắn `STALE_UNVERIFIED` khi mất mạng, đánh thức `syncer_thread`, xác thực lại đệm không đổi về `VALID` hoặc hủy đệm cũ. |
| `syncer.c` | `offline_queue.c`, `cache.c`, `state.c`, `coord_service.c` (TCP) | `flock(sync.lock)` + SQLite + TCP RPC | Phục hồi `IN_FLIGHT`, lấy tác vụ FIFO, tải lên, kéo `v2` sau xung đột, tái định căn nối tiếp (`syncer_rebase_followups`), chỉ xóa `pending/` sau khi chốt. |
| `ui_http.c` | `state.c`, `cache.c`, `offline_queue.c`, `syncer.c` (`sync_cond`) | Gọi hàm C trực tiếp + `local.db` + HTTP/1.1 | Kết nối giao diện trình duyệt (`index.html`/`app.js`) tới cache, hàng đợi ngoại tuyến (xem/sửa tệp chờ gửi) và luồng tải tệp. |

### 8.3 Cây Gọi Hàm Trực Tiếp Từ Tệp Này Sang Tệp Khác Trong Từng Tiến Trình

- **Thư viện dùng chung (`src/common/`):** `codec.c` gọi `crypto_hash.c`; `net.c` gọi `codec.c` + `crypto_hash.c` lo toàn bộ TCP/TLS/khung/luồng tệp; `auth_config.c` đọc cấu hình/token/kiểm tra đường dẫn; `threadpool.c` cấp nhóm luồng cho `coord_main.c` (32) và `storage_main.c` (8); `log.c` ghi nhật ký chung.

```text
[Điều Phối Vice: aegis-coordinator]
coord_main.c (nghe cổng :9000, nhóm 32 luồng)
  ├── coord_db.c       -> mở coordinator.db (SQLite WAL)
  ├── api_status.c     -> máy chủ HTTP/JSON :8080 (chỉ đọc coordinator.db + vòng đệm callbacks.c)
  ├── repair.c         -> vòng quét 3s (coord_db.c -> replication.c -> callbacks.c)
  └── coord_service.c  -> bộ định tuyến RPC cho từng kết nối:
        ├── OP_PING / LIST / GET_VERSION -> coord_db.c
        ├── OP_UPLOAD_START              -> coord_db.c -> replication.c (RF=2) -> coord_db.c -> callbacks.c
        ├── OP_DOWNLOAD_FILE             -> coord_db.c -> replication.c (đọc chuyển đổi dự phòng)
        ├── OP_WATCH_EVENTS              -> callbacks.c (đăng ký / hủy) + TCP keepalive
        └── OP_STORAGE_HB                -> repair.c (repair_handle_heartbeat)

[Nút Lưu Trữ: aegis-storage]
storage_main.c (nghe cổng :9101..9103, nhóm 8 luồng + luồng nhịp tim 3s)
  ├── Yêu cầu RPC đến (từ replication.c):
  │     ├── OP_PUT_FILE_START -> disk.c (tạm -> fsync -> SHA-256 -> rename -> fsync thư mục)
  │     ├── OP_GET_FILE       -> net.c (truyền luồng objects/<key>.dat)
  │     └── OP_DELETE_FILE    -> disk.c (xóa tệp + fsync thư mục)
  └── Nhịp tim gửi đi (tới coord_service.c -> repair.c):
        └── quét đĩa khởi động + OP_STORAGE_HB 3s -> OP_STORAGE_HB_RESP -> disk.c (cắt tỉa theo epoch)

[Trợ Lý Máy Khách Venus: aegis-client]
client_main.c (dòng lệnh CLI + tiến trình nền 4 luồng)
  ├── mở local.db qua cache.c
  ├── các lệnh CLI -> gọi trực tiếp state.c, cache.c, offline_queue.c, syncer.c
  └── 4 luồng chạy nền của daemon:
        ├── Luồng 1: state.c (OP_PING 3s)                  -> cache.c (STALE_UNVERIFIED) / đánh thức syncer.c
        ├── Luồng 2: state.c (WATCH + hỏi 5s / REVAL)     -> cache.c (INVALIDATED / xác thực lại VALID)
        ├── Luồng 3: syncer.c (đồng bộ FIFO)              -> flock(sync.lock) -> RPC Coordinator -> tái định căn -> xóa pending/
        └── Luồng 4: ui_http.c (HTTP :8081)               -> index.html/app.js/styles.css + /local/* -> state/cache/queue
```
Phía trình duyệt, `app.js` hỏi song song **cả** `ui_http.c` (`:8081` `/local/*`, luôn sống lúc mất mạng) **và** `api_status.c` (`:8080` `/api/*`, thông số toàn cụm) mỗi 2 giây.

### 8.4 Chuỗi Tệp Xuyên Tiến Trình Trong 4 Tình Huống Thực Tế

1. **Tải Tệp Lên Từ Web UI Máy Khách A (`RF = 2` + Báo Hủy Đệm Máy Khách B):**  
   `app.js` (`POST /local/upload`) → `ui_http.c` → `offline_queue.c` (`pending/` + `local.db`) → đánh thức `syncer.c` → *(TCP/TLS `OP_UPLOAD_START`)* → `coord_service.c` → `coord_db.c` (`prepare`) → `replication.c` → *(TCP `OP_PUT_FILE_START` × 2)* → `storage_main.c` → `disk.c` (`objects/`) → `coord_db.c` (`BEGIN IMMEDIATE COMMIT`) → `callbacks.c` → *(TCP `OP_EVENT_PUSH`)* → `state.c` (**Máy B**) → `cache.c` (**Máy B** đánh dấu `INVALIDATED`).
2. **Tải Tệp Xuống Trên Máy Khách B (Đệm/Chờ Gửi Cục Bộ So Với Chuyển Đổi Dự Phòng):**  
   `app.js` (`GET /local/download`) → `ui_http.c` → `cache.c` → nếu không `--no-cache` và có bản trong `pending_ops` hoặc `cache/` trạng thái `VALID` khớp SHA-256 thì trả cục bộ (**0 RPC**); ngược lại *(TCP `OP_DOWNLOAD_FILE`)* → `coord_service.c` → `coord_db.c` → `replication.c` → *(TCP `OP_GET_FILE`)* → `storage_main.c` (Storage 1; tự chuyển sang Storage 2 & loại bản hỏng nếu bit-rot) → `cache.c` (`VALID`) → `ui_http.c` → trình duyệt.
3. **Máy Khách A Mất Mạng 300 Giây, Sửa Ngoại Tuyến & Xung Đột + Gộp Trên Web UI:**  
   `state.c` (`OP_PING` lỗi) → `cache.c` (`STALE_UNVERIFIED`) → A xem/sửa tệp chờ qua `app.js` + `offline_queue.c` (`PENDING`). B chốt `v2` trong `coord_db.c`. Khi A có mạng lại → `state.c` xác thực lại tệp không đổi & đánh thức `syncer.c` → `coord_service.c` → `coord_db.c` thấy `base_version (1) != cur_ver (2)` → giữ `v2` & tạo `*.conflict-client-a-*.txt` → `syncer.c` kéo `v2`, gọi `syncer_rebase_followups()`, lưu `conflict_note` → `ui_http.c` → `app.js` mở `#resolve-modal` (`Keep Server` / `Keep Mine` / `Save Merged`).
4. **Nút Lưu Trữ 2 Sập Nguồn & Cụm Tự Phục Hồi `RF = 2`:**  
   `storage_main.c` (Storage 2) ngừng gửi nhịp tim → sau 10 giây, `repair.c` gọi `coord_db.c` (`storage-2 = OFFLINE`, tệp chuyển `DEGRADED`) & `callbacks.c` (`NODE_OFFLINE`) → `repair.c` nhờ `replication.c` đọc từ `storage-1` (`storage_main.c`) và ghi sang `storage-3` (`storage_main.c` → `disk.c`) → `repair.c` chốt `HEALTHY` trong `coord_db.c` → `callbacks.c` ghi `EVENT_REPAIR_DONE` → `api_status.c` → `app.js` đổi Ma trận Bản sao sang xanh `2/2`.

---

# Phần IV — Phân Tích Chuyên Sâu Bên Trong & Đi Qua Từng Dòng Mã Nguồn

## 9. Lưu Trữ Dữ Liệu: Cơ Sở Dữ Liệu SQLite3 WAL & Bố Cục Trên Ổ Đĩa

Cả hai cơ sở dữ liệu mở với `SQLITE_OPEN_FULLMUTEX` và:
```sql
PRAGMA journal_mode=WAL;
PRAGMA synchronous=NORMAL;
PRAGMA busy_timeout=5000;
```

### 9.1 Cơ Sở Dữ Liệu Điều Phối (`coordinator.db` — `src/coordinator/coord_db.c:9-46`)

| Bảng | Các Cột & Khóa | Vai Trò |
| :--- | :--- | :--- |
| **`files`** | `file_id TEXT PRIMARY KEY`, `name TEXT UNIQUE NOT NULL`, `current_version INTEGER NOT NULL`, `sha256 TEXT NOT NULL`, `size_bytes INTEGER NOT NULL`, `status TEXT NOT NULL`, `updated_at INTEGER NOT NULL` | Danh mục tệp chính thức toàn cụm. `file_id` là UUID v4 (tên tệp người dùng không xuất hiện trên đường dẫn Storage). `status` ∈ `{HEALTHY, DEGRADED, UNAVAILABLE}`. |
| **`replicas`** | `file_id`, `version`, `node_id`, `storage_key`, `verified_at`, `PRIMARY KEY (file_id, version, node_id)` | Theo dõi Nút lưu trữ nào giữ `<file_id>_v<version>.dat`. Chỉ mục `idx_replicas_file_ver(file_id, version)`. |
| **`operations`** | `operation_id TEXT PRIMARY KEY`, `file_id`, `result_version`, `status`, `result_name`, `created_at` | Sổ cái chống ghi trùng (`COMMITTED` hoặc `CONFLICT`). Gửi lại trùng `operation_id` trả `OP_STATUS_DEDUP`. Chỉ mục `idx_operations_file(file_id)`. |
| **`storage_nodes`** | `node_id TEXT PRIMARY KEY`, `address`, `status`, `free_bytes`, `last_seen` | Danh bạ nút lưu trữ (`ONLINE` / `OFFLINE`, `"host:port"`, dung lượng trống, mốc mili-giây nhịp tim gần nhất). |

### 9.2 Cơ Sở Dữ Liệu Cục Bộ Máy Khách (`local.db` — `src/client/cache.c:219-256`, `src/client/offline_queue.c:15-45`)

| Bảng | Các Cột & Khóa | Vai Trò |
| :--- | :--- | :--- |
| **`cached_files`** | `file_id TEXT PRIMARY KEY`, `name UNIQUE`, `version`, `sha256`, `size_bytes`, `cache_state`, `local_path`, `updated_at` | Chỉ mục bộ nhớ đệm toàn tệp Venus (`VALID`, `STALE_UNVERIFIED`, `INVALIDATED`). |
| **`pending_ops`** | `operation_id TEXT PRIMARY KEY`, `op_type`, `file_name`, `base_version`, `pending_path`, `sha256`, `size_bytes`, `sync_state`, `conflict_note`, `created_at` | Hàng đợi ngoại tuyến FIFO bền vững (`UPLOAD`/`UPDATE`; `PENDING`, `IN_FLIGHT`, `SYNCED`, `CONFLICT`, `FAILED`). |

### 9.3 Bố Cục Thư Mục Khi Hệ Thống Chạy Trên Ổ Đĩa

```text
<Thư mục AEGIS_DATA_DIR của Coordinator>/
├── coordinator.db (+ -wal, -shm)
└── tmp/   (upload_<uuid>.tmp, read-XXXXXX, repair-XXXXXX — luôn xóa sạch khi hoàn tất)

<Thư mục AEGIS_DATA_DIR của mỗi Nút lưu trữ>/
├── objects/<file_id>_v<version>.dat   (khóa UUID_vN nghiêm ngặt; bất biến trên đĩa)
└── tmp/put-XXXXXX                     (nhận tạm -> fsync -> SHA-256 -> đổi tên nguyên tử)

<Thư mục AEGIS_DATA_DIR của mỗi Máy khách>/
├── local.db (+ -wal, -shm)
├── sync.lock                          (khóa tiến trình flock() giữa daemon & CLI)
├── cache/<file_id>                    (bản sao bộ nhớ đệm toàn tệp đã kiểm tra SHA-256)
├── pending/<operation_id>             (bản sửa ngoại tuyến bền vững: link + unlink + fsync thư mục)
└── tmp/                               (tệp tạm cho sao chép nguyên tử, tải về và Web UI)
```

---

## 10. Giao Thức Mạng Nhị Phân TCP RPC & Bảng Mã Lỗi

Mọi gói tin RPC trên đường truyền đều là `[Tiêu đề 32 byte Big-Endian] + [payload_len byte dữ liệu]`.

### 10.1 Cấu Trúc Tiêu Đề 32 Byte (`include/aegis_proto.h:30-43`, `src/common/codec.c:19-89`)

Bắt buộc kiểm tra lúc biên dịch bằng `_Static_assert(sizeof(aegis_proto_hdr_t) == 32u)`:

| Vị Trí | Kích Thước | Trường | Mã Hóa | Kiểm Tra Hợp Lệ |
| :---: | :---: | :--- | :--- | :--- |
| `0..3` | 4 B | `magic` | `htonl` (`0x41454753`, `"AEGS"`) | Loại bỏ gói tin không thuộc giao thức Aegis (`ERR_INVALID_ARG`). |
| `4` | 1 B | `version` | `uint8_t` (`2`) | Phiên bản giao thức `AEGIS_PROTO_VER = 2`. |
| `5` | 1 B | `msg_type` | `uint8_t` (`aegis_opcode_t`) | Định tuyến tới hàm xử lý (`0x01`–`0x24`). |
| `6..7` | 2 B | `flags` | `htons` | Bit 0 (`0x0001`) = `AEGIS_FLAG_RESPONSE`. |
| `8..15` | 8 B | `request_id` | `aegis_htonll` | Mã đối chiếu yêu cầu và phản hồi. |
| `16..19` | 4 B | `status_code` | `htonl((uint32_t)int32)` | `aegis_err_t` (`0` = OK, số âm = lỗi). |
| `20..23` | 4 B | `payload_len` | `htonl` | Độ dài dữ liệu theo byte (`<= max_len`). |
| `24..27` | 4 B | `payload_crc32` | `htonl` | IEEE 802.3 CRC32 của phần dữ liệu (`0` nếu rỗng). |
| `28..31` | 4 B | `header_crc32` | `htonl` | IEEE 802.3 CRC32 của 28 byte `[0..27]` (lệch 1 bit → `ERR_SHA256_MISMATCH`). |

### 10.2 Danh Sách Đầy Đủ 17 Mã Lệnh RPC (`include/aegis_proto.h:10-28`)

| Mã Lệnh | Mã Hex | Hướng Truyền | Nội Dung & Hành Vi |
| :--- | :---: | :--- | :--- |
| `OP_AUTH_HANDSHAKE` | `0x01` | Máy khách/Lưu trữ → Máy chủ | `rpc_auth_handshake_t` (`token[128]`, `client_id[64]`). Bắt buộc khi cấu hình token. |
| `OP_PING` | `0x02` | Máy khách → Điều phối | Kiểm tra kết nối thật mỗi 3s (hạn chờ `2000 ms`) quyết định `ONLINE`/`OFFLINE`. |
| `OP_LIST_FILES` | `0x03` | Máy khách → Điều phối | Trả `N * aegis_file_meta_t` (BE) sắp theo bảng chữ cái. |
| `OP_GET_VERSION` | `0x04` | Máy khách → Điều phối | Gửi `rpc_file_name_req_t` → Nhận `aegis_file_meta_t` (hỏi dự phòng 5s + xác thực lại khi có mạng). |
| `OP_UPLOAD_START` | `0x05` | Máy khách → Điều phối | `rpc_upload_start_t` + các gói `OP_DATA_CHUNK` + `OP_DATA_END`. |
| `OP_DOWNLOAD_FILE` | `0x06` | Máy khách → Điều phối | `rpc_file_name_req_t` → Coordinator trả `OP_DOWNLOAD_META` + luồng dữ liệu. |
| `OP_DOWNLOAD_META` | `0x07` | Điều phối → Máy khách | Siêu dữ liệu chính thức `aegis_file_meta_t` đi trước các lát cắt tệp. |
| `OP_UPLOAD_RESULT` | `0x08` | Điều phối → Máy khách | `rpc_upload_result_t` (`COMMITTED`/`CONFLICT`/`DEDUP`/`ERROR` kèm tệp chính & xung đột). |
| `OP_WATCH_EVENTS` | `0x09` | Máy khách → Điều phối | Đăng ký socket push dài hạn nhận callback AFS (bật TCP keepalive `15s/5s/3`). |
| `OP_EVENT_PUSH` | `0x0A` | Điều phối → Máy khách | `rpc_event_push_t` (`EVENT_FILE_UPDATED`, `EVENT_FILE_CONFLICT`, `EVENT_REPAIR_DONE`). |
| `OP_DATA_CHUNK` | `0x10` | Hai chiều | Lát cắt dữ liệu thô `<= 64 KiB` (tối đa `50 MiB`). |
| `OP_DATA_END` | `0x11` | Hai chiều | `rpc_data_end_t` (`sha256[65]`, `total_size` BE); bên nhận đối chiếu SHA-256 + `fsync()`. |
| `OP_PUT_FILE_START` | `0x20` | Điều phối → Lưu trữ | `rpc_put_file_start_t` + luồng; Lưu trữ phản hồi SHA-256 65B đã xác thực. |
| `OP_GET_FILE` | `0x21` | Điều phối → Lưu trữ | `rpc_storage_key_req_t` → Lưu trữ truyền luồng `objects/<key>.dat`. |
| `OP_DELETE_FILE` | `0x22` | Điều phối → Lưu trữ | Xóa đối tượng hỏng bit/mồ côi/hoàn tác + `fsync(objects/)`. |
| `OP_STORAGE_HB` | `0x23` | Lưu trữ → Điều phối | `rpc_storage_hb_t` + `key_count * 64B` (nhịp tim 3s + kiểm kê khởi động/quay lại). |
| `OP_STORAGE_HB_RESP` | `0x24` | Điều phối → Lưu trữ | `rpc_storage_hb_resp_t` + `delete_count * 64B` khóa thừa an toàn để cắt tỉa. |

### 10.3 Bảng Mã Lỗi Đầy Đủ (`include/aegis_types.h:19-31`, `aegis_coord_internal.h:20`)

`AEGIS_OK (0)`, `ERR_INVALID_ARG (-1)`, `ERR_UNAUTHORIZED (-2)`, `ERR_NOT_FOUND (-3)`, `ERR_UNAVAILABLE_OFFLINE (-4)`, `ERR_NO_HEALTHY_STORAGE (-5)`, `ERR_REPLICA_FAILED (-6)`, `ERR_SHA256_MISMATCH (-7)`, `ERR_NET_TIMEOUT (-8)`, `ERR_DB_IO (-9)`, `ERR_DISK_IO (-10)`, và mã nội bộ Coordinator `AEGIS_ERR_CONFLICT_RETRY (-11)`.

---

## 11. Giải Thích Chi Tiết Từng Mô-Đun & Từng Dòng Mã Nguồn

### 11.1 Các Tệp Tiêu Đề Hợp Đồng Chung (`include/`)
- **`include/aegis_types.h` (64 dòng):** Hằng số giao thức (`AEGIS_MAGIC=0x41454753u`, `AEGIS_CHUNK_SLICE=65536u`, `AEGIS_MAX_FILE_SIZE=50 MiB`), enum mã lỗi/trạng thái/sức khỏe/sự kiện (D19–50), và `aegis_file_meta_t` (D52–62).
- **`include/aegis_proto.h` (102 dòng):** 17 mã lệnh RPC (D10–28), tiêu đề 32 byte `aegis_proto_hdr_t` kèm `_Static_assert` (D30–43), và 10 cấu trúc gói tin (D45–100).
- **`include/aegis_common.h` (95 dòng):** `aegis_conn_t`, `aegis_config_t`, macro log, và API thư viện `src/common/*.c`.
- **`include/aegis_coord_internal.h` (195 dòng):** `coord_ctx_t`, thứ tự khóa Coordinator (`db_mutex -> node_table_mutex -> callback_hub_mutex`), hàm đổi byte Big-Endian nội tuyến (D71–128) và hook giữa TV2/3/6.
- **`include/aegis_client_internal.h` (150 dòng):** `client_ctx_t`, thứ tự khóa Client (`state_mutex -> db_mutex`), `aegis_cached_file_t`, `aegis_pending_op_t`, hàm đổi byte mạng (D84–107) và hook giữa TV4/5/7.

### 11.2 Thư Viện Tĩnh Dùng Chung (`src/common/` → `libaegis_common.a` — Thành viên 1)
- **`log.c` (66 dòng):** `aegis_log_msg()` có khóa mutex (D27–66) định dạng `[YYYY-MM-DD HH:MM:SS.mmm] [MỨC] tệp:dòng: nội dung` qua `clock_gettime()` + `localtime_r()` và flush `stderr`.
- **`crypto_hash.c` (156 dòng):** IEEE CRC32 không rẽ nhánh (D8–23), băm luồng OpenSSL EVP SHA-256 `sha256_ctx_init/update/final` (D25–78), `sha256_file()` đọc 16 KiB/lần (D80–128), và sinh UUID v4 theo RFC 4122 bằng `RAND_bytes()` (D130–156).
- **`codec.c` (89 dòng):** `aegis_htonll`/`aegis_ntohll` độc lập kiến trúc CPU (D6–17); `codec_pack_hdr()` (D19–48) & `codec_unpack_hdr()` (D50–89) kiểm tra magic, phiên bản và CRC32 28 byte tiêu đề.
- **`auth_config.c` (104 dòng):** `aegis_load_config()` đọc biến môi trường (D15–58), `auth_verify_handshake()` dùng `CRYPTO_memcmp()` hằng thời gian (D60–80), và `aegis_validate_logical_name()` chặn leo thư mục (D82–104).
- **`threadpool.c` (173 dòng):** Nhóm luồng pthread hàng đợi vòng (`worker_main` D26–51, `pool_create` D53–126 thu hồi sạch khi lỗi giữa chừng, `pool_submit` D128–150 có áp lực ngược, `pool_destroy` D152–173 xử lý hết hàng chờ).
- **`net.c` (600 dòng):** `net_ignore_sigpipe()` (D19–25), `SO_RCVTIMEO`/`SO_SNDTIMEO` (D27–47), ngữ cảnh OpenSSL `TLSv1.2+` (D49–86), `net_conn_init/close` (D88–138), `net_listen()` (D140–177), **`net_connect()` không chặn dùng `poll()`** (D179–250 — đảm bảo `OP_PING` ngắt sau `2000 ms`), `net_send_all`/`net_recv_all` cho TCP & TLS trong đó socket TLS chặn thoát ngay khi `WANT_READ`/`WANT_WRITE` quá hạn thay vì kẹt vòng lặp (D252–341), `net_send_frame`/`net_recv_frame` (D343–422), và truyền luồng tệp 64 KiB kèm SHA-256 + `fsync()` (D424–600).

### 11.3 Máy Chủ Điều Phối Vice Coordinator (`src/coordinator/` → `bin/aegis-coordinator`)
- **`coord_main.c` (330 dòng — TV2):** Bắt tín hiệu `SIGINT`/`SIGTERM`, đọc tham số/env (D77–144), `conn_worker_task()` (D146–164), và `main()` (D166–330) khởi tạo SQLite WAL, TLS, CallbackHub, nhóm 32 luồng, luồng HTTP & Tự phục hồi, vòng `poll(250 ms)` và dừng sạch.
- **`coord_db.c` (1.408 dòng — TV2):** Lược đồ WAL (D9–46), `sync_file_health_unlocked()` (D117–170), `populate_replicas_and_health_unlocked()` ưu tiên nút `ONLINE` (D172–230), chống trùng `check_op_dedup_unlocked()` (D277–337), tạo tên xung đột `coord_db_format_conflict_name()` lọc ký tự & cắt gọn (D441–518), `coord_db_prepare_upload()` (D542–618), giao dịch nguyên tử `BEGIN IMMEDIATE` `coord_db_commit_upload()` chặn đua tải lên `AEGIS_ERR_CONFLICT_RETRY` (D701–967), và các hàm truy vấn CRUD (D969–1408).
- **`coord_service.c` (485 dòng — TV2):** `handle_auth_handshake` (D22–54), `handle_list_files`/`handle_get_version` (D56–117), `handle_upload_start` (D119–253 — xả sạch luồng TCP trước khi từ chối sớm, tự lặp 2 lần khi gặp `AEGIS_ERR_CONFLICT_RETRY`, phát sự kiện), `handle_download_file` (D255–291), `handle_watch_events` giữ socket push bật `SO_KEEPALIVE` (`TCP_KEEPIDLE=15`, `TCP_KEEPINTVL=5`, `TCP_KEEPCNT=3`), `poll(200 ms)` và ngắt khi TLS có byte bất thường (D293–380), `handle_storage_hb` (D382–415), và `coord_service_handle_conn` (D461–485).
- **`callbacks.c` (671 dòng — TV3):** Luồng gửi riêng từng máy `cb_writer_main()` (D165–212) nhả khóa trước I/O mạng, hàng đợi 64 khung mỗi máy (D215–255), phát sự kiện lọc máy gửi `cb_broadcast_event()` (D495–520), và vòng đệm lịch sử 200 sự kiện qua `cb_events_json_snapshot()` (D611–671).
- **`api_status.c` (372 dòng — TV3):** Truy vấn SQLite JSON1 chỉ đọc cho `/api/status`, `/api/files`, `/api/nodes` (D28–48), `/api/events`, CORS + Bearer Token (D143–263), và rào chắn từ chối mở công khai thiếu TLS + Token (D308–319).
- **`replication.c` (777 dòng — TV6):** Khóa không lồng nhau `repl_state_mutex` quản lý `inflight_keys[64]` & `staged_keys[256]` kèm thu gọn 3 pha `compact_staged_keys()` (D12–361), `repl_put_node`/`repl_delete_node` (D405–495), `repl_write_rf2()` ghi 2 nút `ONLINE` + hoàn tác an toàn (D497–604), `evict_corrupt_replica()` loại bỏ hỏng bit (D608–689), và `repl_fetch_verified()`/`repl_read_failover()` (D691–777).
- **`repair.c` (560 dòng — TV6):** Đối soát ngược xóa bản ghi ma khi đĩa trống quay lại (D50–134), `repair_handle_heartbeat()` đánh dấu `ONLINE` và chỉ cắt tỉa khi 2 nút trực tuyến khác đã giữ bản mới nhất (D136–349), giao dịch có điều kiện `publish_repair()` (D353–397), `repair_file()` (D432–516), và luồng nền `coord_repair_thread()` ngưỡng `10.000 ms` (D518–560).

### 11.4 Nút Lưu Trữ Storage Node (`src/storage/` → `bin/aegis-storage` — Thành viên 6)
- **`disk.c` (321 dòng):** Vòng `publish_ring` 256 phần tử theo dõi `publish_epoch` & `durable_epoch` (D14–74), kiểm tra khóa `<uuid>_v<ver>` qua `disk_validate_key()` (D76–102), `disk_receive_object()` không giữ `publish_mutex` khi băm SHA-256 50 MiB hay gọi `fsync(directory_fd)` (D113–261), và xóa/cắt tỉa theo epoch (D263–321).
- **`storage_main.c` (549 dòng):** Máy chủ RPC 8 luồng `serve()` (D104–188), nhịp tim phân trang `32.759` khóa/lô & cắt tỉa `send_hb_batch()`/`heartbeat()`/`send_heartbeats()` (D190–447), và `main()` gửi kiểm kê khởi động **trước khi** mở nhận lệnh ghi (D449–549).

### 11.5 Trợ Lý Máy Khách Venus Client (`src/client/` → `bin/aegis-client`)
- **`cache.c` (862 dòng — TV4):** Sao chép nguyên tử 64 KiB `copy_file_atomic()` (D90–199), mở DB WAL `cache_init_db()`/`cache_open_ctx()` (D219–344), `cache_put_local()` băm ngoài `db_mutex` (D346–428), hủy đệm & gắn `STALE_UNVERIFIED` (D430–652), `find_latest_pending_local()` sắp theo `created_at DESC, rowid DESC` (D654–685), `download_via_rpc()` (D687–769), và `cache_read_file()` đọc bản chờ gửi hoặc đệm `VALID` (`0 RPC`) khi trực tuyến, đọc bản chờ/đệm (`STALE_UNVERIFIED`) khi ngoại tuyến, hoặc trả `ERR_UNAVAILABLE_OFFLINE` (D771–862).
- **`state.c` (367 dòng — TV4):** `state_connect_and_auth()` dọn sạch FD qua `goto cleanup` (D36–87), `state_set_online()` đánh thức `sync_cond` khi có mạng lại và gắn `STALE_UNVERIFIED` ngoài `state_mutex` khi mất mạng (D111–140), `state_ping_once()` (D142–173), `state_handle_event_push()` (D175–193), `state_poll_versions_once()` hủy bản cũ và xác thực lại bản `STALE_UNVERIFIED` không đổi về `VALID` (D195–272), cùng `state_ping_thread` (3s) & `state_watch_thread` (push + 5s poll) (D274–367).
- **`offline_queue.c` (785 dòng — TV5):** Sao chép độc quyền `O_CREAT|O_EXCL` `queue_copy_file()` (D79–214), cất tệp bền vững `link()`+`unlink()`+`fsync(dir_fd)` `queue_stage_file()` (D216–383), và `BEGIN IMMEDIATE` `queue_enqueue_upload()`/`queue_latest_pending_path()` (D385–785).
- **`syncer.c` (1.013 dòng — TV5):** Lấy tác vụ FIFO nguyên tử `UPDATE ... RETURNING` `syncer_claim_next()` giữ đúng 1 `IN_FLIGHT` (D41–206), phục hồi sau sập nguồn `syncer_recover_inflight()` (D208–236), `syncer_finish_operation()` (D238–323), giãn cách `1..30s` (D325–335), `syncer_send_upload()`/`syncer_recv_upload_result()` (D450–712), **`syncer_rebase_followups()`** tái định căn các bản sửa nối tiếp (D781–828), `syncer_run_once()` khóa `flock(sync.lock)` kéo `v2` & chỉ xóa `pending/` sau chốt (D830–953), và `syncer_thread()` (D955–1013).
- **`client_main.c` (445 dòng — TV5):** Bộ phân tích CLI `cli_parse_args()` (`upload`, `download [--no-cache]`, `ls`, `status`, `sync`, `daemon [--ui-port]`, D78–199), `cli_list_files()`/`cli_upload()` (D207–315), 4 luồng nền + `sigwait()` `cli_daemon()` (D317–367), và `main()` (D369–445).

### 11.6 Giao Diện Web Cục Bộ & Cầu Nối HTTP (`src/ui/` — Thành viên 7)
- **`ui_http.c` (1.195 dòng):** Bộ dựng JSON RFC 8259 `json_buf_t` (D27–142), bộ phân tích HTTP/truy vấn (D212–399), `GET /local/status`, `/local/files`, `/local/queue` sắp `created_at DESC, rowid DESC` (D438–627), máy chủ tĩnh 4 tệp trong danh sách trắng chặn `/../../etc/passwd` (D629–688), `POST /local/upload` luồng tới 50 MiB kèm bảo vệ CSRF `X-Aegis-UI: 1` (D730–914), `GET /local/download` kèm `X-Aegis-Source` (D916–1033), và vòng lặp HTTP Cùng Nguồn `ui_http_thread()` (D1116–1195).
- **Giao Diện Thuần Không CDN (`src/ui/web/`):** `index.html` (642 dòng — 3 thẻ + Tải lên/Sửa + Hộp thoại `#resolve-modal` + biểu đồ `OP_PING`), `app.js` (1.850 dòng — hỏi song song 2s, sắp mới nhất lên đầu `sortNewestFirst` D77–84, thẻ URL hash `#files/#sync/#cluster` D1844–1847, xem/sửa tệp chờ gửi lúc ngoại tuyến D279–360, sơ đồ SVG D607–740, Ma trận `RF=2` D742–826, Hộp thoại giải quyết xung đột song song 2 cột D1435–1623, phím tắt), và `styles.css` (1.656 dòng — chủ đề Sáng & Tối).

---

## 12. Mô Hình Đa Luồng, Thứ Tự Khóa & An Toàn Bộ Nhớ / Khi Sập Nguồn

### 12.1 Thứ Tự Khóa Nghiêm Ngặt (Triệt Tiêu Bế Tắc — Deadlock)
1. **Thứ Tự Khóa Trong Coordinator (`include/aegis_coord_internal.h:50-52`):**
   `1. ctx->db_mutex` → `2. ctx->node_table_mutex` → `3. hub->mutex` → `4. subscriber->queue_mutex`.
   - Tuyệt đối không lấy khóa trước khi đang giữ khóa sau; không giữ bất kỳ mutex nào xuyên qua TCP `send`/`recv` hay `fsync()`.
   - `repl_state_mutex` (`replication.c:29-30`) không lồng với `ctx->db_mutex` (dùng cơ chế thu gọn 3 pha).
2. **Thứ Tự Khóa Trong Máy Khách (`include/aegis_client_internal.h:58-60`):**
   `1. ctx->state_mutex` → `2. ctx->db_mutex`.
   - An toàn giữa tiến trình: `syncer_run_once()` giữ `flock(LOCK_EX)` trên `<data_dir>/sync.lock` để CLI và `daemon` không tranh chấp `local.db` hay `pending/`.
3. **Vòng Xuất Bản Storage (`disk.c:21-51`):** `publish_mutex` chỉ bảo vệ thao tác tức thời (`stat`/`rename`/`unlink` và vòng epoch), không giữ qua bước băm SHA-256 hay `fsync(directory_fd)`.

### 12.2 Nguyên Tắc Bền Vững Khi Sập Nguồn & An Toàn Bộ Nhớ
- **Ghi Tệp Nguyên Tử Ở Mọi Nơi:** `tệp tạm -> fsync -> xác thực SHA-256 -> rename()` (hoặc `link()`+`unlink()`), kèm `fsync()` thư mục cha (`objects/`, `pending/`).
- **Delete-After-Commit:** Không bao giờ xóa `pending/<op_id>` trước khi Coordinator trả `COMMITTED`/`DEDUP`/`CONFLICT`, `local.db` đã lưu xong và các bản sửa nối tiếp đã được tái định căn.
- **Dọn Dẹp Một Lối Thoát `cleanup:`:** Giải phóng mọi bộ nhớ cấp phát, FD, `sqlite3_stmt *` và `EVP_MD_CTX *` trên cả nhánh lỗi lẫn thành công.
- **Không Rò Rỉ Byte Đệm & Miễn Nhiễm `SIGPIPE`:** `memset(&s, 0, sizeof(s))` trước khi băm/gửi; gọi `net_ignore_sigpipe()` khi khởi động.

---

## 13. Kiến Trúc Bảo Mật & Phòng Chống Tấn Công

| Mối Đe Dọa | Biện Pháp Phòng Chống Đã Triển Khai | Vị Trí Mã Nguồn |
| :--- | :--- | :--- |
| **Nghe Lén Đường Truyền / MITM** | OpenSSL `TLSv1.2+` (`TLS1_2_VERSION`) bật `SSL_VERIFY_PEER` với Let's Encrypt hoặc CA gốc nội bộ (`gen-tls.sh`). | `src/common/net.c:49-86`, `deploy/aws/gen-tls.sh` |
| **Truy Cập RPC / API Trái Phép** | Bắt buộc `OP_AUTH_HANDSHAKE` và HTTP `Authorization: Bearer <token>`, so khớp hằng thời gian `CRYPTO_memcmp()`. | `auth_config.c:60-80`, `coord_service.c`, `api_status.c:173-207` |
| **Vô Tình Mở HTTP Không Mã Hóa** | `api_status.c` từ chối lắng nghe ngoài `localhost` nếu thiếu đồng thời TLS và Token, trừ khi bật `AEGIS_HTTP_ALLOW_INSECURE_BIND=1` trong Docker. | `src/coordinator/api_status.c:308-319` |
| **Tấn Công Leo Thư Mục (`../`)** | Bảo vệ 3 lớp: `aegis_validate_logical_name()` chặn `/`, `\`, `..`; khóa Storage chỉ nhận `<uuid>_v<ver>.dat`; `ui_http.c` chỉ trả 4 tệp danh sách trắng. | `auth_config.c:82-104`, `disk.c:76-102`, `ui_http.c:1095-1113` |
| **CSRF / Đánh Cắp Cache Cục Bộ** | `ui_http.c` bỏ `CORS *` (Cùng Nguồn), mở cổng về `127.0.0.1`, và bắt buộc `X-Aegis-UI: 1` cho `POST /local/upload` (`403` nếu thiếu). | `src/ui/ui_http.c:183-210, 757-762`, `docker-compose.yml:131` |
| **Tiêm Mã SQL (SQL Injection)** | 100% câu lệnh tham số hóa `sqlite3_prepare_v2()` + `sqlite3_bind_*()` trên mọi mô-đun DB. | `coord_db.c`, `cache.c`, `offline_queue.c`, `syncer.c`, `repair.c`, `replication.c` |
| **Lộ Cổng Storage Trên Đám Mây** | AWS VPC SG `aegisfs-storage-sg` khóa cổng `:9101–9103` chỉ cho phép nhận từ `aegisfs-coord-sg`. | `deploy/aws/vpc-security-groups.md:33-41` |
| **Hỏng Bit / Cạn Kiệt RAM (DoS)** | CRC32 tiêu đề & dữ liệu, SHA-256 đầu-cuối, giới hạn tệp 50 MiB, lát 64 KiB, khung điều khiển 2 MiB, nhóm luồng và hàng đợi 64 mục giới hạn cứng. | `codec.c`, `net.c`, `replication.c`, `callbacks.c` |

---

## 14. Các Trường Hợp Biên & Kỹ Thuật Bảo Vệ Tinh Tế

1. **Xả Sạch Luồng TCP Trước Khi Từ Chối Sớm (`coord_service.c:168-175`):** Luôn đọc hết `OP_DATA_CHUNK` + `OP_DATA_END` kể cả với bản tin trùng `OP_STATUS_DEDUP` để không lệch khung TCP.
2. **Đua Tải Lên Đồng Thời (`AEGIS_ERR_CONFLICT_RETRY` — `coord_service.c:200-240`):** Máy đến sau tự sao lưu lại dưới UUID xung đột mới và chốt sạch thành `OP_STATUS_CONFLICT`.
3. **Phát Hiện Hỏng Bit & Loại Bản Hỏng (`replication.c:608-743`):** Lệch SHA-256 lập tức chuyển sang bản sao #2, xóa bản ghi & tệp hỏng trên nút #1 để `coord_repair_thread` tự chữa lại sang nút #3.
4. **Nút Lưu Trữ Quay Lại Với Đĩa Trống (`storage_main.c:482-488`, `repair.c:50-134`):** Kiểm kê khởi động `COMPLETE` chạy *trước khi* nhận ghi; Coordinator dọn bản ghi ma *trước khi* bật `ONLINE` và bảo vệ bản đang ghi bằng `repl_snapshot_active_keys()`.
5. **Hoàn Tác An Toàn 1 Trên 2 Nút (`replication.c:576-590`):** Chỉ xóa bản mồ côi trên Nút 1 sau khi kiểm tra chắc khóa chưa có trong staging hay DB.
6. **Thứ Tự Bền Vững Khi Ghi Trùng `PUT` (`disk.c:159-251`):** `PUT` gửi lại vẫn đối chiếu `durable_epoch < seen_epoch` và gọi `fsync(directory_fd)` trước khi ACK.
7. **Phân Trang Nhịp Tim 32.759 Khóa (`storage_main.c:360-409`):** Chia lô danh sách lớn qua kết nối mới bằng cờ `__AEGIS_INVENTORY_PARTIAL__` để nằm dưới trần khung 2 MiB.
8. **Sửa Nối Tiếp Ngoại Tuyến, Tái Định Căn & Đọc Chính Bản Chờ (`cache.c:795-829`, `syncer.c:781-828`):** Lệnh đọc ưu tiên bản `pending_ops` mới nhất (kể cả lúc mới kết nối lại chờ đẩy hàng đợi và lúc mất mạng), đồng thời `syncer_rebase_followups()` tự cập nhật `base_version` cho các bản sửa kế tiếp.
9. **Thoát Vòng Timeout TLS & Xác Thực Lại Đệm (`net.c:264-322`, `coord_service.c:329-376`, `state.c:244-262`):** Socket TLS chặn ngắt sạch khi `WANT_READ`/`WANT_WRITE` quá hạn (`ERR_NET_TIMEOUT`), watcher bật TCP keepalive, và luồng hỏi khi có mạng lại tự chuyển các tệp `STALE_UNVERIFIED` không đổi trở về `VALID`.
10. **Hai Cầu Mạng Docker Cho Phép Demo Trình Duyệt Lúc Mất Mạng (`docker-compose.yml:168-177`):** Cầu `aegisfs_host_ui` xếp trước `aegisfs_net` nên cổng `127.0.0.1:8081` luôn mở dù ngắt `aegisfs_net`.

---

# Phần V — Biên Dịch, Triển Khai, Kiểm Thử & Quản Trị Dự Án

## 15. Hệ Thống Biên Dịch (`Makefile`) & Danh Sách Đầy Đủ Biến Môi Trường

### 15.1 Các Lệnh `Makefile` Chính (187 dòng)
Cờ biên dịch: `-std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pedantic -O2 -Iinclude -pthread` (`-fsanitize=address,undefined` cho ASan/kiểm thử).

| Lệnh | Tác Dụng |
| :--- | :--- |
| `make check-headers` | Kiểm tra cú pháp độc lập cho 3 tệp tiêu đề cốt lõi (`-fsyntax-only`). |
| `make all` | Biên dịch `build/libaegis_common.a`, `build/ui_http.o`, `bin/aegis-coordinator`, `bin/aegis-storage`, `bin/aegis-client`. |
| `make asan` | Biên dịch cả 3 tiến trình (`bin/aegis-*-asan`) + `test_ui_http` bật ASan + UBSan. |
| `make test-unit` | Chạy đủ 7 bộ unit test dưới ASan/UBSan (`test-common`, `test-coord`, `test-callbacks`, `test-cache`, `test-sync`, `test-storage`, `test-ui`). Lưu ý: `test-sync` biên dịch `client_main.c` với `-Dmain=aegis_client_cli_main` để test CLI trực tiếp. |
| `make docker-up` / `docker-down` | Khởi chạy / dọn dẹp phòng thí nghiệm Docker 6 container. |
| `make test-e2e` / `test-e2e-fast` | Chạy bộ E2E Kịch bản 1–5 (`300s` ngắt mạng thật so với `15s` chạy nhanh). |
| `make clean` | Xóa sạch `build/` và `bin/`. |

### 15.2 Bảng Tham Chiếu Đầy Đủ Các Biến Môi Trường

| Biến Môi Trường | Mặc Định | Tiến Trình Dùng | Ý Nghĩa |
| :--- | :--- | :--- | :--- |
| `AEGIS_BIND_IP` | `0.0.0.0` | Coord, Storage | IP lắng nghe TCP RPC & API HTTP `:8080`. |
| `AEGIS_PORT` / `AEGIS_COORD_PORT` | `9000` | Cả 3 tiến trình | Cổng TCP RPC của Coordinator (`--port` ghi đè). |
| `AEGIS_COORD_HOST` | `127.0.0.1` | Storage, Client | Tên miền/IP Coordinator (`coordinator` trong Docker, domain trên AWS). |
| `AEGIS_HTTP_PORT` | `8080` | Coordinator | Cổng API HTTP/HTTPS giám sát (`--http-port` ghi đè). |
| `AEGIS_HTTP_ALLOW_INSECURE_BIND` | `0` (`1` trong Docker) | Coordinator | Cho phép mở HTTP không TLS ngoài `localhost` chỉ trong Docker cục bộ. |
| `AEGIS_NODE_ID` / `AEGIS_STORAGE_HOST` / `AEGIS_STORAGE_PORT` | `storage-1` / `$NODE_ID` / `9101` | Storage | ID nút, địa chỉ quảng bá trong nhịp tim và cổng RPC (`9101–9103`). |
| `AEGIS_CLIENT_ID` | `client-a` | Client | Định danh duy nhất của máy khách dùng trong xác thực và tên `.conflict-<client>-<ts>`. |
| `AEGIS_DATA_DIR` | `./data` | Cả 3 tiến trình | Thư mục dữ liệu bền vững (`coordinator.db`, `objects/`, `local.db` + `cache/` + `pending/`). |
| `AEGIS_UI_BIND_IP` / `AEGIS_UI_PORT` / `AEGIS_UI_WEB_DIR` | `0.0.0.0` / `8081` / `src/ui/web` | Client (`ui_http.c`) | IP lắng nghe, cổng và thư mục tĩnh cho Giao diện Web cục bộ. |
| `AEGIS_COORD_HTTP_URL` | `http://<coord>:8080` | Client (`ui_http.c`) | Đường dẫn API cụm truyền cho trình duyệt qua `/local/status`. |
| `AEGIS_CLIENT_TOKEN` | *(trống)* | Cả 3 tiến trình | Token bí mật chung cho `OP_AUTH_HANDSHAKE` và `:8080` (bắt buộc trên AWS). |
| `AEGIS_TLS_ENABLED` / `AEGIS_TLS_ENABLE` | `0` | Cả 3 tiến trình | Bật mã hóa OpenSSL `TLSv1.2+` (`1` hoặc `true`). |
| `AEGIS_TLS_CERT` / `KEY` / `CA` | *(trống)* | Cả 3 tiến trình | Đường dẫn PEM chứng chỉ máy chủ, khóa bí mật và chứng chỉ CA gốc. |
| `AEGIS_IO_TIMEOUT_MS` | `10000` | Thư viện chung | Thời hạn chờ socket mặc định (`100..600000 ms`). |

---

## 16. Triển Khai: Docker Chaos Lab & Đám Mây AWS EC2 (Tối Ưu Chi Phí)

- **Đóng Gói Docker Đa Tầng (`deploy/Dockerfile.{coord,storage,client}`):** Biên dịch C11 trên `debian:bookworm-slim`; ảnh chạy cuối cùng chỉ chứa `libsqlite3-0`, `libssl3`, `ca-certificates`, tệp nhị phân và phân vùng `/data`.
- **Phòng Thí Nghiệm 6 Container (`deploy/docker-compose.yml`):** `coordinator`, `storage-1..3`, `client-a`, `client-b` với 6 volume độc lập và 2 cầu mạng (`aegisfs_host_ui` + `aegisfs_net`).
- **Đám Mây AWS EC2 (`deploy/aws/`):**
  - **Khu vực:** Singapore `ap-southeast-1` (chung AZ `ap-southeast-1a`, ~35–50 ms RTT từ Việt Nam, `$0` lưu lượng nội bộ cùng AZ).
  - **Multi-EC2 (Tối ưu):** `1x t3.micro`/`t4g.nano` Coordinator + `3x` Storage EC2 (`8 GiB gp3`, không NAT Gateway tiết kiệm ~$43/tháng, tổng ~$0.00–$0.20/buổi). Cách ly qua `aegisfs-coord-sg` và `aegisfs-storage-sg`.
  - **Kịch bản:** `gen-tls.sh` (CA gốc 2048-bit & chứng chỉ SAN) và `ec2-setup.sh` (`--mode single|coordinator|storage`, `--letsencrypt`, tự tạo token 192-bit lưu `/etc/aegisfs/coord.env` quyền `chmod 600`).

---

## 17. Kiểm Thử & Đảm Bảo Chất Lượng (Kiểm Thử Đơn Vị + Kiểm Thử Sự Cố Tự Động)

### 17.1 Toàn Bộ 7 Bộ Kiểm Thử Đơn Vị C11 (Chạy Dưới ASan + UBSan)

| Tệp Nhị Phân | Tệp Mã Nguồn (Số Dòng) | Các Điểm Kiểm Chứng Nổi Bật |
| :--- | :--- | :--- |
| `test_common` | `tests/unit/test_common.c` (233) | Thứ tự byte, khung 32B + lật 1 bit CRC32, IEEE CRC32, SHA-256(`"abc"`), UUID v4, chặn đường dẫn, xác thực token, pool 64 tác vụ, luồng TCP 200 KiB. |
| `test_coord_db` | `tests/unit/test_coord_db.c` (732) | Chế độ WAL, đặt tên/cắt gọn xung đột, `v1`→chống trùng→`v2`→xung đột ngoại tuyến + `AEGIS_ERR_CONFLICT_RETRY`, `DEGRADED`→`HEALTHY`, khởi động lại DB, RPC nội bộ. |
| `test_callbacks` | `tests/unit/test_callbacks.c` (312) | Luồng đẩy `socketpair()`, lọc nguồn gửi, vòng 200 sự kiện tràn vòng (`205` lần đẩy), thoát ký tự JSON, HTTP `:8080`. |
| `test_cache` | `tests/unit/test_cache.c` (414) | Trúng đệm ấm (`0 RPC`), phát hiện sửa đĩa bằng SHA-256, hủy đệm, đọc ngoại tuyến `STALE_UNVERIFIED` + `ERR_UNAVAILABLE_OFFLINE`, giả lập RPC. |
| `test_sync` | `tests/unit/test_sync.c` (1.831) | Mở lại DB hàng đợi, sao chép độc quyền & chặn >50 MiB, cất tệp nguyên tử, bảo vệ `IN_FLIGHT`, FIFO, phục hồi sự cố, xung đột, backoff `1..30s`, RPC tải lên, CLI. |
| `test_storage_repair` | `tests/unit/test_storage_repair.c` (752) | Kiểm tra khóa & cắt tỉa epoch, hoàn tác 1/2 nút & đồng thời, chuyển đổi dự phòng + loại hỏng bit, tự phục hồi, bảo vệ đua đối soát ngược. |
| `test_ui_http` | `tests/unit/test_ui_http.c` (273) | `/local/status|files|queue`, danh sách trắng chặn `/../../etc/passwd`, Cùng Nguồn (không `CORS *`), `POST /local/upload` CSRF `403` & `201`, tải ngoại tuyến `X-Aegis-Source: STALE_UNVERIFIED`, dừng luồng sạch. |

### 17.2 Bộ Kiểm Thử Sự Cố Tự Động Toàn Hệ Thống (`tests/e2e/run_e2e.sh` — 262 dòng)
Tự động chạy Kịch bản 1–5 trên cụm Docker 6 container kèm `trap cleanup_safety EXIT`, xác minh SHA-256 từng bit qua tải lên, tải lạnh/ấm, ngắt mạng thật 300 giây + khởi động lại + tệp xung đột, giết `storage-2` + chuyển đổi dự phòng + thời gian tự phục hồi `RF=2`, và khởi động lại Coordinator.

---

## 18. Giám Sát, Ghi Nhật Ký & Bảng Điều Khiển Trực Quan

- **Nhật Ký Có Cấu Trúc (`log.c`):** Xuất ra `stderr` kèm mili-giây, mức độ nghiêm trọng và vị trí `tệp:dòng`.
- **API Giám Sát Coordinator (`:8080`, `api_status.c`):** `/api/status`, `/api/files`, `/api/nodes`, `/api/events` (200 sự kiện gần nhất từ `callbacks.c`).
- **API Cục Bộ Máy Khách (`:8081/:8082`, `ui_http.c`):** `/local/status`, `/local/files`, `/local/queue`, `/local/upload`, `/local/download` — hoạt động 100% lúc mất mạng.
- **Bảng Điều Khiển Trực Quan (`src/ui/web/`):** Biểu đồ nhịp tim `OP_PING` 24 cột, điều hướng URL hash (`#files`, `#sync`, `#cluster`), sắp xếp mới nhất lên đầu, xem/sửa tệp chờ gửi ngoại tuyến, Sơ đồ Cụm SVG, Ma trận `RF=2` tương tác được, Hộp thoại gộp xung đột song song 2 cột và Giao diện Sáng/Tối.

---

## 19. Giới Hạn Thực Tế, Hướng Phát Triển & Phân Công 7 Thành Viên

### 19.1 Đánh Giá Trung Thực Giới Hạn & Hướng Nâng Cấp

| Giới Hạn Hiện Tại | Nguyên Nhân (Phạm Vi Đồ Án 5 Ngày) | Hướng Phát Triển Tương Lai |
| :--- | :--- | :--- |
| **Một Coordinator Duy Nhất (Điểm Lỗi Đơn Tầng Điều Khiển)** | Chạy 1 nút SQLite WAL (dữ liệu an toàn khi khởi động lại và máy khách sống tốt khi ngoại tuyến, nhưng tạm dừng chốt bản mới trong lúc Coordinator tắt). | Cụm 3 Coordinator độ sẵn sàng cao dùng đồng thuận **Raft**. |
| **Sao Lưu Nguyên Tệp `RF = 2` (Giới Hạn 50 MiB)** | Tránh sự phức tạp của thu gom mảnh tệp và khóa phân tán cấp khối trong 5 ngày. | Chia khối 4 MiB định địa chỉ theo nội dung (kiểu GFS/HDFS) cho tệp nhiều GB. |
| **Mất Đồng Thời Cả 2 Nút Giữ Bản Sao** | Mất 1 trong 3 nút tự phục hồi hoàn toàn; mất cả 2 nút giữ tệp làm tệp chuyển `FILE_UNAVAILABLE`. | Cấu hình `RF = 3` hoặc mã xóa sửa lỗi Reed-Solomon. |
| **Giới Hạn Kết Nối Watch & Chưa Gắn Nhân FUSE** | Mỗi `OP_WATCH_EVENTS` giữ 1 luồng trong nhóm 32 luồng của Coordinator; người dùng thao tác qua CLI & Web UI. | Gom watcher vào 1 luồng `epoll`/`poll` chung cho hàng trăm máy khách + `libfuse3` POSIX mount + dọn phiên bản cũ theo TTL. |

### 19.2 Lộ Trình 4 Sprint, Kịch Bản Thuyết Trình 10–12 Phút & Phân Công 7 Thành Viên

- **4 Sprint Trong 5 Ngày:** **Sprint 1 (Ngày 1):** Đóng băng header ngày 1 + thư viện `libaegis_common.a` RPC/TLS/SHA-256 + lược đồ SQLite WAL + khung Web UI; **Sprint 2 (Ngày 2–3 sáng):** Chia sẻ 2 máy khách + nhân bản `RF=2` + đệm toàn tệp + Web UI cục bộ; **Sprint 3 (Ngày 3 chiều–4 sáng):** Mất mạng thật 300s `OP_PING` + hàng đợi FIFO & tái định căn + bảo toàn xung đột + callback AFS + tự phục hồi `RF=2`; **Sprint 4 (Ngày 4 chiều–5):** Bộ Chaos E2E 5 kịch bản + AWS EC2 + hộp thoại gộp xung đột + chuẩn hóa ASan/UBSan.
- **Mạch Câu Chuyện Thuyết Trình 10–12 Phút ([`docs/09-presentation-and-demo.md`](file:///D:/LT/AegisFS/docs/09-presentation-and-demo.md)):** Dẫn dắt liền mạch một mạch logic duy nhất — *(1) Bài toán Topic 6 & AFS → (2) Kiến trúc & lý do từng kết nối + 4 Sprint → (3) Giới thiệu từng Màn hình & Khối UI trước khi demo → (4) Demo trực tiếp kèm terminal log nhìn rõ RPC → (5) Chiều sâu thiết kế, giới hạn trung thực & Hỏi Đáp* — ưu tiên chiều sâu kiến trúc thay vì liệt kê lan man tính năng phụ.
- **Quy Trình Quản Trị Nhóm:** Đóng băng các tệp tiêu đề hợp đồng ngay Ngày 1 (`include/aegis_*.h`, mọi thay đổi sau đó phải có PR `[CONTRACT]` được nhóm duyệt), bảo vệ nhánh `main`, dùng Conventional Commits, duyệt mã chéo và bắt buộc vượt qua `make all && make test-unit` không cảnh báo dưới `-Werror` cùng ASan/UBSan:

| Vai Trò | Mảng Phụ Trách | Các Tệp Sở Hữu | Slide |
| :--- | :--- | :--- | :---: |
| **Thành viên 1** | Giao Thức RPC, Mạng/TLS, Băm/Mã Hóa, Xác Thực & Thư Viện Chung | `include/aegis_{types,proto,common}.h`, `src/common/*.c`, `tests/unit/test_common.c` | 2–3 |
| **Thành viên 2** | Lõi Vice Coordinator, SQLite WAL & Bộ Xử Lý Xung Đột | `include/aegis_coord_internal.h`, `src/coordinator/{coord_main,coord_db,coord_service}.c`, `tests/unit/test_coord_db.c` | 4–5 |
| **Thành viên 3** | Luồng Hủy Đệm AFS Callback & API Giám Sát Cụm (`:8080`) | `src/coordinator/{callbacks,api_status}.c`, `tests/unit/test_callbacks.c` | 6–7 |
| **Thành viên 4** | Bộ Nhớ Đệm Venus & Máy Trạng Thái Kết Nối Ping/Watch | `include/aegis_client_internal.h`, `src/client/{cache,state}.c`, `tests/unit/test_cache.c` | 8–9 |
| **Thành viên 5** | Hàng Đợi Ngoại Tuyến, Bộ Đồng Bộ FIFO & Công Cụ Dòng Lệnh CLI | `src/client/{client_main,offline_queue,syncer}.c`, `tests/unit/test_sync.c` | 10–11 |
| **Thành viên 6** | 3 Nút Lưu Trữ, Sao Lưu `RF = 2` & Cơ Chế Tự Phục Hồi | `src/storage/{storage_main,disk}.c`, `src/coordinator/{replication,repair}.c`, `tests/unit/test_storage_repair.c` | 12–13 |
| **Thành viên 7** | Giao Diện Web, Docker Chaos Lab, AWS EC2, Kiểm Thử E2E & Makefile | `Makefile`, `src/ui/*`, `deploy/*`, `tests/e2e/run_e2e.sh`, `tests/unit/test_ui_http.c` | 1, 14–16 |
