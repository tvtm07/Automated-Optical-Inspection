import pandas as pd
from collections import Counter

# 1. Đọc dữ liệu của 3 người
df1 = pd.read_csv('nhan_nguoi1.csv')
df2 = pd.read_csv('nhan_nguoi2.csv')
df3 = pd.read_csv('nhan_nguoi3.csv')

# 2. Gom 3 cột nhãn vào 1 bảng
df_merged = df1[['stem', 'pad_index', 'path']].copy()
df_merged['label_1'] = df1['label']
df_merged['label_2'] = df2['label']
df_merged['label_3'] = df3['label']

# 3. Hàm kiểm tra phiếu bầu (Majority Voting)
def bieu_quyet(row):
    nhan = [str(x).lower() for x in [row['label_1'], row['label_2'], row['label_3']] if pd.notna(x)]
    if not nhan:
        return 'drop'
        
    counts = Counter(nhan)
    most_common, num_votes = counts.most_common(1)[0]
    
    # Nếu có từ 2 người đồng tình trở lên
    if num_votes >= 2:
        return most_common
    else:
        # Nếu mỗi người 1 ý (vd: good, ng, u) -> Bỏ
        return 'drop'

# 4. Chạy biểu quyết
df_merged['final_label'] = df_merged.apply(bieu_quyet, axis=1)

# 5. Lọc chỉ lấy tập dữ liệu sạch (GOOD và NG)
df_train = df_merged[df_merged['final_label'].isin(['good', 'ng'])].copy()

# 6. Chỉnh lại format cho giống file gốc
df_train['label'] = df_train['final_label']
df_train['by'] = 'majority_vote'
df_final = df_train[['stem', 'pad_index', 'path', 'label', 'by']]

# 7. Lưu ra file tổng
df_final.to_csv('tong_hop_nhan.csv', index=False)
print(f"Hoàn tất! Đã xuất file tong_hop_nhan.csv với {len(df_final)} ảnh.")